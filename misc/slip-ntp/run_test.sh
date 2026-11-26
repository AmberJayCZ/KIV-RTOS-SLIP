#!/usr/bin/env bash
# Run the complete host-side NTP-over-SLIP verification against a booted Pi.
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
RUN_DIR="${SLIP_NTP_RUN_DIR:-/tmp/slip-ntp}"
TTY_DEV="${1:-}"
WAIT_SECONDS="${2:-120}"
HOST_IP="192.168.0.1"
PI_IP="192.168.0.2"
CAPTURE="$RUN_DIR/capture.pcap"

if [[ -z "$TTY_DEV" ]]; then
    echo "usage: sudo $0 <serial-device> [timeout-seconds]" >&2
    echo "example: sudo $0 /dev/ttyUSB0 120" >&2
    exit 2
fi

if [[ "$(id -u)" -ne 0 ]]; then
    echo "error: this script must run as root" >&2
    exit 1
fi

RESPONDER_PID=""
TCPDUMP_PID=""
SLIP_READY=0

stop_process() {
    local pid="${1:-}"

    if [[ -z "$pid" ]] || ! kill -0 "$pid" 2>/dev/null; then
        return
    fi

    kill -TERM "$pid" 2>/dev/null || true
    for _ in $(seq 1 20); do
        if ! kill -0 "$pid" 2>/dev/null; then
            break
        fi
        sleep 0.1
    done

    kill -KILL "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
}

cleanup() {
    set +e

    stop_process "$TCPDUMP_PID"
    stop_process "$RESPONDER_PID"

    if [[ "$SLIP_READY" -eq 1 ]]; then
        "$SCRIPT_DIR/host_teardown.sh" "$TTY_DEV" >/dev/null 2>&1 || true
    fi
}

trap cleanup EXIT
trap 'exit 130' INT TERM

mkdir -p "$RUN_DIR"
rm -f "$CAPTURE" "$RUN_DIR/responder.log" "$RUN_DIR/tcpdump.log" "$RUN_DIR/verify.log"

if "$SCRIPT_DIR/host_setup.sh" "$TTY_DEV" "$HOST_IP/24"; then
    SLIP_READY=1
fi

python3 "$SCRIPT_DIR/ntp_responder.py" --bind "$HOST_IP" >"$RUN_DIR/responder.log" 2>&1 &
RESPONDER_PID=$!
sleep 0.5

if ! kill -0 "$RESPONDER_PID" 2>/dev/null; then
    echo "error: NTP responder failed to start" >&2
    cat "$RUN_DIR/responder.log" >&2
    exit 1
fi

tcpdump -i sl0 -nn -s 0 -U -w "$CAPTURE" 'udp port 123' >"$RUN_DIR/tcpdump.log" 2>&1 &
TCPDUMP_PID=$!
sleep 0.5

if ! kill -0 "$TCPDUMP_PID" 2>/dev/null; then
    echo "error: tcpdump failed to start" >&2
    cat "$RUN_DIR/tcpdump.log" >&2
    exit 1
fi

echo "Waiting up to ${WAIT_SECONDS}s for NTP traffic from ${PI_IP}."
echo "Reset or power-cycle the Pi now. The OLED should show the synchronized UTC clock."
echo

START=$SECONDS
PASSED=0

while (( SECONDS - START < WAIT_SECONDS )); do
    if python3 "$SCRIPT_DIR/verify_capture.py" "$CAPTURE" --pi "$PI_IP" --host "$HOST_IP" \
        >"$RUN_DIR/verify.log" 2>&1; then
        PASSED=1
        break
    fi

    sleep 2
done

stop_process "$TCPDUMP_PID"
TCPDUMP_PID=""

python3 "$SCRIPT_DIR/verify_capture.py" "$CAPTURE" --pi "$PI_IP" --host "$HOST_IP" \
    >"$RUN_DIR/verify.log" 2>&1
FINAL_STATUS=$?

cat "$RUN_DIR/verify.log"

echo
if [[ "$FINAL_STATUS" -eq 0 ]]; then
    echo "PASS: host received a valid NTP response over SLIP."
    echo "Capture: $CAPTURE"
    echo "Responder log: $RUN_DIR/responder.log"
    exit 0
fi

echo "FAIL: no matching NTP request/response pair within ${WAIT_SECONDS}s." >&2
echo "Capture: $CAPTURE" >&2
echo "Responder log: $RUN_DIR/responder.log" >&2
echo "tcpdump log: $RUN_DIR/tcpdump.log" >&2
exit 1

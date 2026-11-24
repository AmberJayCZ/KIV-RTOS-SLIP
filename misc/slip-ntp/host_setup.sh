#!/usr/bin/env bash
# Attach a Linux serial port to a SLIP interface for the KIV-RTOS NTP test.
set -euo pipefail

TTY_DEV="${1:-}"
HOST_CIDR="${2:-192.168.0.1/24}"
RUN_DIR="${SLIP_NTP_RUN_DIR:-/tmp/slip-ntp}"

if [[ -z "$TTY_DEV" ]]; then
    echo "usage: sudo $0 <serial-device> [host-cidr]" >&2
    echo "example: sudo $0 /dev/ttyUSB0 192.168.0.1/24" >&2
    exit 2
fi

if [[ "$(id -u)" -ne 0 ]]; then
    echo "error: this script must run as root" >&2
    exit 1
fi

if [[ ! -c "$TTY_DEV" ]]; then
    echo "error: $TTY_DEV is not a character device" >&2
    exit 1
fi

if ip link show sl0 >/dev/null 2>&1; then
    echo "error: sl0 already exists; run host_teardown.sh first" >&2
    exit 1
fi

if ! command -v slattach >/dev/null 2>&1; then
    echo "error: slattach is missing (install net-tools)" >&2
    exit 1
fi

mkdir -p "$RUN_DIR"
printf '%s\n' "$TTY_DEV" > "$RUN_DIR/tty"
: > "$RUN_DIR/slattach.log"

slattach -L -p slip -s 115200 "$TTY_DEV" >"$RUN_DIR/slattach.log" 2>&1 &
SLATTACH_PID=$!
printf '%s\n' "$SLATTACH_PID" > "$RUN_DIR/slattach.pid"

for _ in $(seq 1 50); do
    if ip link show sl0 >/dev/null 2>&1; then
        break
    fi

    if ! kill -0 "$SLATTACH_PID" 2>/dev/null; then
        echo "error: slattach exited before creating sl0" >&2
        cat "$RUN_DIR/slattach.log" >&2 || true
        exit 1
    fi

    sleep 0.1
done

if ! ip link show sl0 >/dev/null 2>&1; then
    echo "error: sl0 was not created" >&2
    cat "$RUN_DIR/slattach.log" >&2 || true
    exit 1
fi

ip addr add "$HOST_CIDR" dev sl0
ip link set sl0 up

echo "SLIP host interface ready:"
ip -brief addr show dev sl0

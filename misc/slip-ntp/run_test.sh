#!/usr/bin/env bash
# Run the complete host-side NTP-over-SLIP verification against a booted Pi.
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
RUN_DIR="${SLIP_NTP_RUN_DIR:-/tmp/slip-ntp}"
TTY_DEV=""
WAIT_SECONDS="120"
RECEIVE_MODE="${SLIP_NTP_RECEIVE:-packet}"
HOST_IP="192.168.0.1"
PI_IP="192.168.0.2"
CAPTURE="$RUN_DIR/capture.pcap"

usage() {
	cat >&2 <<EOF
usage: sudo $0 [--receive packet|udp] [--no-bypass] <serial-device> [timeout-seconds]

  --receive packet   sniff requests with AF_PACKET, bypassing local UDP delivery
                     (default; this is the original test)
  --receive udp      receive requests on a normal UDP socket (no bypass)
  --no-bypass        alias for --receive udp
  --                 stop option parsing

examples:
  sudo $0 /dev/ttyUSB0 120
  sudo $0 --no-bypass /dev/ttyUSB0
EOF
}

POSITIONAL=()

while [[ $# -gt 0 ]]; do
	case "$1" in
		--receive)
			if [[ $# -lt 2 ]]; then
				echo "error: --receive needs packet or udp" >&2
				usage
				exit 2
			fi
			RECEIVE_MODE="$2"
			shift 2
			;;
		--receive=*)
			RECEIVE_MODE="${1#*=}"
			shift
			;;
		--no-bypass)
			RECEIVE_MODE="udp"
			shift
			;;
		-h|--help)
			usage
			exit 0
			;;
		--)
			shift
			POSITIONAL+=("$@")
			break
			;;
		-*)
			echo "error: unknown option: $1" >&2
			usage
			exit 2
			;;
		*)
			POSITIONAL+=("$1")
			shift
			;;
	esac
done

if [[ ${#POSITIONAL[@]} -gt 0 ]]; then
	TTY_DEV="${POSITIONAL[0]}"
fi

if [[ ${#POSITIONAL[@]} -gt 1 ]]; then
	WAIT_SECONDS="${POSITIONAL[1]}"
fi

if [[ ${#POSITIONAL[@]} -gt 2 ]]; then
	echo "error: too many positional arguments" >&2
	usage
	exit 2
fi

if [[ "$RECEIVE_MODE" != "packet" && "$RECEIVE_MODE" != "udp" ]]; then
	echo "error: --receive must be 'packet' or 'udp' (got '$RECEIVE_MODE')" >&2
	usage
	exit 2
fi

if [[ -z "$TTY_DEV" ]]; then
	usage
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

PREBUILD_CWD=$(pwd)

cd "$SCRIPT_DIR/../../sources"
bash build.sh
cd "$PREBUILD_CWD"

cd "$SCRIPT_DIR/../../"
sudo ./misc/flasher/uart_flasher ./sources/build/kernel.srec "$TTY_DEV"
cd "$PREBUILD_CWD"

mkdir -p "$RUN_DIR"
rm -f "$CAPTURE" "$RUN_DIR/responder.log" "$RUN_DIR/tcpdump.log" "$RUN_DIR/verify.log"

# A responder left behind by an earlier interrupted run can keep the UDP port
# bound while logging to a stale file, silently swallowing every request.
for oldpid in $(pgrep -f 'ntp_responder\.py' || true); do
    if [[ "$oldpid" -ne "$$" ]]; then
        kill -TERM "$oldpid" 2>/dev/null || true
    fi
done
sleep 0.2

if "$SCRIPT_DIR/host_setup.sh" "$TTY_DEV" "$HOST_IP/24"; then
	SLIP_READY=1
fi

python3 "$SCRIPT_DIR/ntp_responder.py" --bind "$HOST_IP" --receive "$RECEIVE_MODE" \
	>"$RUN_DIR/responder.log" 2>&1 &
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

if [[ "$RECEIVE_MODE" == "udp" ]]; then
	echo "Receive path: normal UDP socket (no bypass)."
else
	echo "Receive path: AF_PACKET sniffing (bypasses local UDP delivery)."
fi

echo "Waiting up to ${WAIT_SECONDS}s for NTP traffic from ${PI_IP}."
cat <<EOF
Reset or power-cycle the Pi now. Watch the OLED to see how far startup gets:
  "NTP client / opening DEV:slip"   -> waiting for the Pi to open the SLIP device
  "DEV:slip failed / check driver"  -> SLIP driver could not open the MiniUART
  "SLIP config failed / no socket"  -> the socket rejected the NTP configuration
  "NTP: no reply / 192.168.0.1:123" -> Pi is running but this host is not answering
  "YYYY-MM-DD / HH:MM:SS UTC"       -> synchronized; NTP traffic should be captured
EOF
echo

START=$SECONDS
PASSED=0

while ((SECONDS - START < WAIT_SECONDS)); do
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
	if [[ "$RECEIVE_MODE" == "udp" ]]; then
		echo "PASS: normal UDP receive path delivered a valid NTP response over SLIP."
	else
		echo "PASS: host received a valid NTP response over SLIP (AF_PACKET receive path)."
	fi
	echo "Capture: $CAPTURE"
	echo "Responder log: $RUN_DIR/responder.log"
	exit 0
fi

echo "FAIL: no matching NTP request/response pair within ${WAIT_SECONDS}s." >&2
echo "Diagnostic checklist:" >&2
echo "  - OLED still on 'opening DEV:slip'? Re-flash and reset the Pi; the NTP task never reached the query loop." >&2
echo "  - OLED on 'DEV:slip failed'? Check that no other task holds DEV:uart/0 (see the SLIP driver init)." >&2
echo "  - OLED on 'NTP: no reply'? Confirm the responder log below lists requests from $PI_IP." >&2
echo "  - Confirm the adapter is on $TTY_DEV and wired to GPIO14/15 as described in README.md." >&2
if [[ "$RECEIVE_MODE" == "udp" ]]; then
	echo "  - Normal-UDP mode saw no request: this is the host kernel delivery problem, not the Pi." >&2
	echo "    Re-run without --no-bypass to confirm the Pi is sending, then inspect:" >&2
	echo "      ss -lunp | grep ':123'" >&2
	echo "      sudo firewall-cmd --zone=public --list-all   # Fedora/RHEL firewalld" >&2
	echo "      sudo nft list ruleset   # or: sudo iptables-save" >&2
	echo "      sysctl net.ipv4.conf.sl0.rp_filter net.ipv4.conf.all.rp_filter" >&2
	echo "    On firewalld hosts, allow the SLIP subnet to reach UDP 123, e.g.:" >&2
	echo "      sudo firewall-cmd --add-service=ntp   # temporary, default zone" >&2
fi
echo "Capture: $CAPTURE" >&2
echo "Responder log: $RUN_DIR/responder.log" >&2
echo "tcpdump log: $RUN_DIR/tcpdump.log" >&2
exit 1

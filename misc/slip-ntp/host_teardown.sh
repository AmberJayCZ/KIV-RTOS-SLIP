#!/usr/bin/env bash
# Detach the SLIP host interface and restore the serial line discipline.
set -euo pipefail

RUN_DIR="${SLIP_NTP_RUN_DIR:-/tmp/slip-ntp}"
TTY_DEV="${1:-}"

if [[ "$(id -u)" -ne 0 ]]; then
    echo "error: this script must run as root" >&2
    exit 1
fi

if [[ -z "$TTY_DEV" && -f "$RUN_DIR/tty" ]]; then
    TTY_DEV="$(cat "$RUN_DIR/tty")"
fi

if [[ -f "$RUN_DIR/slattach.pid" ]]; then
    SLATTACH_PID="$(cat "$RUN_DIR/slattach.pid")"
    if kill -0 "$SLATTACH_PID" 2>/dev/null; then
        kill -TERM "$SLATTACH_PID" 2>/dev/null || true
        wait "$SLATTACH_PID" 2>/dev/null || true
    fi

    rm -f "$RUN_DIR/slattach.pid"
fi

ip link del sl0 2>/dev/null || true

if [[ -n "$TTY_DEV" && -c "$TTY_DEV" ]] && command -v slattach >/dev/null 2>&1; then
    slattach -p tty -e "$TTY_DEV" >/dev/null 2>&1 || true
fi

rm -f "$RUN_DIR/tty"
echo "SLIP host interface removed."

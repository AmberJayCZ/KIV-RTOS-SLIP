#!/usr/bin/env python3
"""Local SNTP responder for the KIV-RTOS SLIP NTP test."""

import argparse
import socket
import struct
import sys
import time

NTP_EPOCH_OFFSET = 2208988800
NTP_PACKET_SIZE = 48
NTP_MODE_CLIENT = 3
NTP_MODE_SERVER = 4


def ntp_timestamp(seconds: float) -> bytes:
    whole = int(seconds)
    fraction = int((seconds - whole) * (1 << 32)) & 0xFFFFFFFF
    return struct.pack("!II", (whole + NTP_EPOCH_OFFSET) & 0xFFFFFFFF, fraction)


def build_response(request: bytes) -> bytes:
    now = time.time()
    version = max(3, min(4, (request[0] >> 3) & 0x07))
    stratum = 1
    poll = request[2] if request[2] != 0 else 3

    response = bytearray(NTP_PACKET_SIZE)
    response[0] = (version << 3) | NTP_MODE_SERVER
    response[1] = stratum
    response[2] = poll
    response[3] = 0xEC  # precision 2^-20 s
    response[4:8] = struct.pack("!I", 0)  # root delay
    response[8:12] = struct.pack("!I", 0x00000001)  # root dispersion
    response[12:16] = b"LOCL"
    response[16:24] = ntp_timestamp(now - 1.0)  # reference timestamp
    response[24:32] = request[40:48]  # origin = client transmit timestamp
    response[32:40] = ntp_timestamp(now)  # receive timestamp
    response[40:48] = ntp_timestamp(now)  # transmit timestamp T3
    return bytes(response)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", default="192.168.0.1", help="IPv4 address to bind")
    parser.add_argument("--port", type=int, default=123, help="UDP port to bind")
    args = parser.parse_args()

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)

    try:
        sock.bind((args.bind, args.port))
    except OSError as exc:
        print(f"error: cannot bind {args.bind}:{args.port}: {exc}", file=sys.stderr)
        print("hint: stop chronyd/ntpd or another service using UDP port 123", file=sys.stderr)
        return 1

    print(f"NTP responder listening on {args.bind}:{args.port}", flush=True)

    try:
        while True:
            data, peer = sock.recvfrom(2048)
            if len(data) < NTP_PACKET_SIZE:
                print(f"ignore short packet ({len(data)} B) from {peer}", flush=True)
                continue

            mode = data[0] & 0x07
            version = (data[0] >> 3) & 0x07
            if mode != NTP_MODE_CLIENT:
                print(f"ignore mode {mode} packet from {peer}", flush=True)
                continue

            response = build_response(data)
            sock.sendto(response, peer)
            print(
                f"request from {peer[0]}:{peer[1]} v{version} -> response "
                f"stratum={response[1]} t3={time.strftime('%Y-%m-%d %H:%M:%S', time.gmtime())} UTC",
                flush=True,
            )
    except KeyboardInterrupt:
        print("NTP responder stopped.", flush=True)
    finally:
        sock.close()

    return 0


if __name__ == "__main__":
    raise SystemExit(main())

#!/usr/bin/env python3
"""Local SNTP responder for the KIV-RTOS SLIP NTP test.

Receives requests by sniffing raw frames on sl0 (tcpdump sees them there even
when the kernel UDP stack does not deliver them) and sends replies through a
regular UDP socket so the kernel routes them back over sl0.
"""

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


def parse_raw_frame(frame: bytes, port: int):
    """Parse a RAW-link IPv4/UDP frame from sl0 into (src, sport, payload)."""
    if len(frame) < 28 or (frame[0] >> 4) != 4:
        return None

    ihl = (frame[0] & 0x0F) * 4
    if ihl < 20 or frame[9] != 17:  # UDP
        return None

    total_length = struct.unpack("!H", frame[2:4])[0]
    if total_length < ihl + 8 or total_length > len(frame):
        return None

    src = ".".join(str(b) for b in frame[12:16])
    dst = ".".join(str(b) for b in frame[16:20])
    sport, dport, udp_length, _ = struct.unpack("!HHHH", frame[ihl:ihl + 8])
    if dport != port or udp_length < 8 or ihl + udp_length > total_length:
        return None

    payload = frame[ihl + 8:ihl + udp_length]
    return src, dst, sport, dport, payload


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", default="192.168.0.1", help="IPv4 address to bind")
    parser.add_argument("--port", type=int, default=123, help="UDP port to bind")
    parser.add_argument("--iface", default="sl0", help="interface to sniff for requests")
    args = parser.parse_args()

    # UDP socket for replies. The kernel routes them back to the Pi over sl0.
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        sock.bind((args.bind, args.port))
    except OSError as exc:
        print(f"error: cannot bind {args.bind}:{args.port}: {exc}", file=sys.stderr)
        print("hint: stop chronyd/ntpd or another service using UDP port 123", file=sys.stderr)
        return 1

    # Raw socket for receiving. tcpdump sees the frames on sl0 through the same
    # path, so this works even if the kernel UDP stack does not deliver them.
    try:
        # ETH_P_ALL matches tcpdump's capture path; the dport==123 filter below
        # keeps our own outgoing replies from being treated as requests.
        sniffer = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(0x0003))
        sniffer.bind((args.iface, 0))
    except OSError as exc:
        print(f"error: cannot sniff {args.iface}: {exc}", file=sys.stderr)
        print("hint: run this script as root", file=sys.stderr)
        return 1

    print(f"NTP responder listening on {args.bind}:{args.port}, sniffing {args.iface}", flush=True)

    def handle(data: bytes, peer_addr: str, peer_port: int) -> None:
        if len(data) < NTP_PACKET_SIZE:
            print(f"ignore short packet ({len(data)} B) from {peer_addr}", flush=True)
            return

        mode = data[0] & 0x07
        version = (data[0] >> 3) & 0x07
        if mode != NTP_MODE_CLIENT:
            print(f"ignore mode {mode} packet from {peer_addr}", flush=True)
            return

        response = build_response(data)
        sock.sendto(response, (peer_addr, peer_port))
        print(
            f"request from {peer_addr}:{peer_port} v{version} -> response "
            f"stratum={response[1]} t3={time.strftime('%Y-%m-%d %H:%M:%S', time.gmtime())} UTC",
            flush=True,
        )

    try:
        while True:
            frame, _ = sniffer.recvfrom(2048)
            parsed = parse_raw_frame(frame, args.port)
            if parsed is None:
                continue
            src, _dst, sport, _dport, payload = parsed
            handle(payload, src, sport)
    except KeyboardInterrupt:
        print("NTP responder stopped.", flush=True)
    finally:
        sniffer.close()
        sock.close()

    return 0


if __name__ == "__main__":
    raise SystemExit(main())

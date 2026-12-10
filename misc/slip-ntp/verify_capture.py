#!/usr/bin/env python3
"""Validate an NTP-over-SLIP packet capture from the KIV-RTOS test."""

import argparse
import datetime
import struct
import sys

NTP_EPOCH_OFFSET = 2208988800
NTP_PACKET_SIZE = 48
NTP_MODE_CLIENT = 3
NTP_MODE_SERVER = 4

PCAP_MAGICS = {
    b"\xa1\xb2\xc3\xd4": ">",
    b"\xd4\xc3\xb2\xa1": "<",
    b"\xa1\xb2\x3c\x4d": ">",
    b"\x4d\x3c\xb2\xa1": "<",
}


class Packet:
    def __init__(self, index, timestamp, frame):
        self.index = index
        self.timestamp = timestamp
        self.frame = frame

        self.src_ip = None
        self.dst_ip = None
        self.src_port = None
        self.dst_port = None
        self.payload = None
        self.ip_checksum_ok = False

    @property
    def is_request(self):
        return self.src_port == 12345 and self.dst_port == 123 and self.mode == NTP_MODE_CLIENT

    @property
    def is_response(self):
        return self.src_port == 123 and self.dst_port == 12345 and self.mode == NTP_MODE_SERVER

    @property
    def mode(self):
        return self.payload[0] & 0x07 if self.payload else -1

    @property
    def version(self):
        return (self.payload[0] >> 3) & 0x07 if self.payload else -1

    @property
    def stratum(self):
        return self.payload[1] if self.payload else -1

    @property
    def transmit(self):
        return self.payload[40:48] if self.payload else b""

    @property
    def origin(self):
        return self.payload[24:32] if self.payload else b""

    def endpoint(self):
        return f"{self.src_ip}:{self.src_port} -> {self.dst_ip}:{self.dst_port}"


def checksum_ok(data: bytes) -> bool:
    if len(data) % 2:
        data += b"\x00"

    total = sum(struct.unpack(f"!{len(data) // 2}H", data))
    while total >> 16:
        total = (total & 0xFFFF) + (total >> 16)

    return total == 0xFFFF


def parse_ipv4(frame: bytes):
    """Find an IPv4/UDP packet inside common pcap link-layer headers."""
    limit = min(len(frame) - 20, 128)

    for offset in range(0, limit + 1):
        version_ihl = frame[offset]
        if (version_ihl >> 4) != 4:
            continue

        ihl = (version_ihl & 0x0F) * 4
        if ihl < 20 or offset + ihl + 8 > len(frame):
            continue

        total_length = struct.unpack("!H", frame[offset + 2:offset + 4])[0]
        if total_length < ihl + 8 or offset + total_length > len(frame):
            continue

        if frame[offset + 9] != 17:  # UDP
            continue

        udp_offset = offset + ihl
        src_port, dst_port, udp_length = struct.unpack("!HHH", frame[udp_offset:udp_offset + 6])
        if src_port != 123 and dst_port != 123:
            continue

        if udp_length < 8 or udp_offset + udp_length > offset + total_length:
            continue

        packet = Packet(0, 0, frame)
        packet.src_ip = ".".join(str(b) for b in frame[offset + 12:offset + 16])
        packet.dst_ip = ".".join(str(b) for b in frame[offset + 16:offset + 20])
        packet.src_port = src_port
        packet.dst_port = dst_port
        packet.payload = frame[udp_offset + 8:udp_offset + udp_length]
        packet.ip_checksum_ok = checksum_ok(frame[offset:offset + ihl])
        return packet

    return None


def read_pcap(path: str):
    with open(path, "rb") as handle:
        global_header = handle.read(24)
        if len(global_header) < 24:
            raise ValueError("pcap file is empty or incomplete")

        endian = PCAP_MAGICS.get(global_header[:4])
        if endian is None:
            raise ValueError("unsupported pcap magic")

        packets = []
        index = 0

        while True:
            record_header = handle.read(16)
            if len(record_header) < 16:
                break

            ts_sec, ts_frac, incl_len, _ = struct.unpack(f"{endian}IIII", record_header)
            frame = handle.read(incl_len)
            if len(frame) < incl_len:
                break  # tcpdump may still be appending the last record

            index += 1
            parsed = parse_ipv4(frame)
            if parsed is None:
                continue

            parsed.index = index
            parsed.timestamp = ts_sec + ts_frac / 1_000_000.0
            packets.append(parsed)

        return packets


def format_ntp_timestamp(timestamp: bytes) -> str:
    seconds = struct.unpack("!I", timestamp[:4])[0]
    unix_seconds = seconds - NTP_EPOCH_OFFSET
    return datetime.datetime.fromtimestamp(unix_seconds, tz=datetime.timezone.utc).strftime(
        "%Y-%m-%d %H:%M:%S UTC"
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", help="pcap file written by tcpdump on sl0")
    parser.add_argument("--pi", default="192.168.0.2", help="expected Pi address")
    parser.add_argument("--host", default="192.168.0.1", help="expected host address")
    args = parser.parse_args()

    try:
        packets = read_pcap(args.capture)
    except (OSError, ValueError) as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        return 1

    requests = []
    responses = []

    for packet in packets:
        if not packet.ip_checksum_ok:
            print(f"FAIL: packet #{packet.index} has an invalid IPv4 checksum")
            return 1

        if packet.src_ip == args.pi and packet.dst_ip == args.host and packet.is_request:
            requests.append(packet)
        elif packet.src_ip == args.host and packet.dst_ip == args.pi and packet.is_response:
            responses.append(packet)

    print(f"captured {len(packets)} IPv4/UDP packet(s) with UDP port 123")
    print(f"NTP requests:  {len(requests)}")
    print(f"NTP responses: {len(responses)}")

    if not requests:
        print("FAIL: no NTP request from the Pi was captured")
        return 1

    for request in requests:
        print(
            f"  request  #{request.index} {request.endpoint()} "
            f"v{request.version} cookie={request.transmit.hex()}"
        )

    for response in responses:
        print(
            f"  response #{response.index} {response.endpoint()} "
            f"v{response.version} stratum={response.stratum} "
            f"t3={format_ntp_timestamp(response.transmit)}"
        )

    for response in responses:
        if response.stratum < 1 or response.stratum > 15:
            print(f"warning: response {response.index} has stratum {response.stratum}")
            continue

        if response.version < 3 or response.version > 4:
            print(f"warning: response {response.index} has version {response.version}")
            continue

        for request in requests:
            if (
                request.transmit == response.origin
                and response.transmit >= request.transmit
                and response.timestamp > request.timestamp
            ):
                print(
                    f"PASS: response #{response.index} matched request #{request.index}; "
                    f"origin timestamp echoed correctly"
                )
                print(f"      server time T3 = {format_ntp_timestamp(response.transmit)}")
                return 0

    print("FAIL: no response matched the transmit timestamp of a captured request")
    return 1


if __name__ == "__main__":
    raise SystemExit(main())

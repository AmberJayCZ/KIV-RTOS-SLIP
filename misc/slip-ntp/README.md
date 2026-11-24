# NTP over SLIP test

This directory contains host-side tooling for the KIV-RTOS NTP task. The kernel side uses
`DEV:slip` on the Raspberry Pi MiniUART (GPIO14/15, 115200 8N1) and a fixed IPv4/UDP
configuration:

| Endpoint | Address | Port |
| --- | --- | --- |
| Raspberry Pi (client) | `192.168.0.2` | `12345` |
| Linux host (server) | `192.168.0.1` | `123` |

The client requests time, validates the server response and displays UTC on the OLED as
`YYYY-MM-DD` and `HH:MM:SS UTC`.

## Wiring

Connect a 3.3 V USB-UART adapter to the Pi header:

| Raspberry Pi | USB-UART adapter |
| --- | --- |
| GPIO14 / physical pin 8 (TXD) | RXD |
| GPIO15 / physical pin 10 (RXD) | TXD |
| GND / physical pin 6 | GND |

Do not connect the adapter's VCC to the Pi while the Pi is powered separately. The MiniUART
uses 3.3 V logic; a 5 V adapter can damage the Pi.

## Build and boot

Build the kernel from the repository root:

```sh
cd sources
./build.sh
```

Flash or copy `sources/build/kernel.img` to the Pi's boot partition and boot it from the SD
card. Do not keep the SREC/UART flasher attached while running the SLIP test: the kernel
takes ownership of the same MiniUART.

## Automated test

Install `net-tools`, `tcpdump` and Python 3 on the host, then run as root:

```sh
sudo ./run_test.sh /dev/ttyUSB0
```

The script:

1. attaches the serial port with `slattach -L -p slip -s 115200`,
2. creates `sl0` and assigns `192.168.0.1/24`,
3. starts the local NTP responder on UDP port 123,
4. captures traffic on `sl0`,
5. waits for a Pi request and a matching server response, and
6. prints PASS or FAIL.

Reset or power-cycle the Pi when prompted. The default timeout is 120 seconds:

```sh
sudo ./run_test.sh /dev/ttyUSB0 180
```

The capture, responder log and parser output are left in `/tmp/slip-ntp/`.

## Manual test

```sh
sudo ./host_setup.sh /dev/ttyUSB0
sudo python3 ntp_responder.py --bind 192.168.0.1

# In another terminal, optionally capture traffic:
sudo tcpdump -i sl0 -nn -vv 'udp port 123'

# Reset the Pi, then validate a capture:
python3 verify_capture.py /tmp/slip-ntp/capture.pcap

sudo ./host_teardown.sh /dev/ttyUSB0
```

`ntp_responder.py` answers with the host's current UTC time. It logs every request and
response, including the transmit timestamp used as T3.

## Troubleshooting

- **No `sl0` appears**: check that the adapter is not held by `ModemManager` or a getty.
  `slattach` must use `-p slip`; its default protocol is compressed SLIP, which this driver
  does not implement.
- **No NTP response**: UDP port 123 is privileged and may already be used by `chronyd` or
  `ntpd`. Stop that service or run the responder on a machine where port 123 is free.
- **Requests are sent but no reply arrives**: verify the Pi TX/RX lines are crossed and both
  sides use 115200 8N1. The Pi transmits on GPIO14.
- **Link works only after a reset**: this is expected. The NTP task starts at boot and retries
  every two seconds until a server replies.
- **OLED stays on `NTP: no reply`**: inspect the responder log and the packet capture. The
  task retries indefinitely and re-syncs every minute after the first success.

## Fixed-stack limitations

The test stack intentionally supports only fixed-header IPv4/UDP: no IP options,
fragmentation, QoS, TCP, or variable-length headers. Outgoing UDP checksums are zero
(legal for IPv4) and incoming UDP checksums are not verified. The IPv4 header checksum is
validated in both directions.

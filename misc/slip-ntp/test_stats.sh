#!/usr/bin/env bash

set -euo pipefail

echo "cat /proc/net/snmp | grep -A1 Udp"
cat /proc/net/snmp | grep -A1 Udp

echo "ss -lunp | grep ':123'"
sudo ss -lunp | grep ':123'

echo "cat /proc/net/snmp | grep -A1 Udp"
sudo cat /proc/net/snmp | grep -A1 Udp

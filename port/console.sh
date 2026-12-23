#!/bin/bash
set -eu
cd "$(dirname "$0")"
umask 077
if [[ ${1:-} == start || ${1:-} == start-passive ]]; then
 connect=--replay-on-connect
 if [[ $1 == start-passive ]]; then connect=--passive-connect; fi
 exec systemd-run --user --unit=t733-console --collect --working-directory="$PWD" -p UMask=0077 -p RuntimeMaxSec=6h "$PWD/.venv/bin/python3" -u "$PWD/device/tools/t733-usb-console.py" --output "$PWD/logs/t733-console" "$connect"
fi
exec .venv/bin/python3 device/tools/t733-usb-console.py --output logs/t733-console --command "${1:-host-status}"

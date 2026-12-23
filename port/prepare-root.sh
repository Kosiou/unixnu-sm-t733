#!/bin/bash
set -euo pipefail
umask 077
cd "$(dirname "$0")"
source env.sh
mkdir -p logs
test ! -e device/.cache/inputs/data.dbr || { echo "Use a separate input preparation checkout"; exit 1; }
exec >> logs/prepare-root.log 2>&1
date
cd device
mkdir -p .cache/inputs .cache/firmware
if [[ ! -L .cache/firmware/t733-inputs ]]; then ln -s ../inputs .cache/firmware/t733-inputs; fi
export PYTHONUNBUFFERED=1
u=(python3 "$UNIXNU_BASE/unixnu")
opts=(-D . --out build/work)
ip=build/work/ipsw/21H461
root="$PWD/build/work/gts7fewifi/ipados-17.7.11-21H461/gts7fewifi/userdata"
space() { if (( $(df -B1 --output=avail . | tail -1) < $1 )); then echo "Insufficient free space for next step"; exit 1; fi; }
space 26000000000
"${u[@]}" ipsw fetch StaticTrustCache 'Cryptex1,SystemTrustCache' "${opts[@]}"
if [[ ! -s build/trust/original-static-system.bundle ]]; then
python3 scripts/prepare-system-trust.py --static "$ip/044-76040-038.dmg.trustcache" --system "$ip/044-76034-038.dmg.trustcache" --output build/trust
fi
"${u[@]}" build userdata "${opts[@]}"
space "$(( $(stat -c %s "$root/userdata-root.img") + 5368709120 ))"
python3 scripts/prepare-root-policies.py --root-image "$root/userdata-root.img" --layout "$root/userdata-root.json" --volumes package/root-volumes.json --manifest-tool "$UNIXNU_BASE/kits/VerifiedRoot/tools/manifest.py" --output "$T733_HOME/private-policies"
python3 scripts/import-build-inputs.py --policies "$T733_HOME/private-policies" --trust-cache build/trust/original-static-system.bundle
echo 'Root inputs ready'

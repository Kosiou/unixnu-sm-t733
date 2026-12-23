#!/bin/bash
# Prepare a private Linux build. No device, ADB or partition access.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
export UNIXNU_RECORD_HASHES=0 PYTHONDONTWRITEBYTECODE=1
export T733_INPUTS="$(realpath -e "${T733_INPUTS:?Set T733_INPUTS to your external input directory}")"
[[ -d "$T733_INPUTS" && "$PWD" != *[[:space:]]* ]] || exit 2
git config --local core.hooksPath .githooks
git submodule update --init --recursive --jobs 4
python3 -B scripts/prepare-wpss.py
if [[ ! -x port/.venv/bin/python3 ]]; then
    python3 -m venv port/.venv
fi
port/.venv/bin/python3 -m pip install --disable-pip-version-check -q -r port/requirements.txt
source port/env.sh
for tool in fdtget fdtoverlay llvm-nm llvm-ar xcrun unifdef clang cmake ninja dtc curl; do
    command -v "$tool" >/dev/null || { echo "Missing tool $tool" >&2; exit 2; }
done
test -x "$UNIXNU_TOOLCHAIN/CommandLineTools/usr/bin/ld"
test -x "$UNIXNU_TOOLCHAIN/llvm/bin/clang"
if [[ $# == 0 ]]; then
    set -- "$(PYTHONPATH=port/rebuild76/wifi python3 -B -c 'from radio_versions import TAG; print(TAG)')"
fi
exec bash port/rebuild76/wifi/candidate-radio.sh "$@"

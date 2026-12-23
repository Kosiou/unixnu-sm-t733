#!/bin/bash
# Called from the port directory. This private platform kernel is never deployed.
set -euo pipefail
umask 077
out=$(realpath -e "${1:?WPSS output directory}")
base=$out/platform
board=$base/board
test "$out" = "$(realpath device/build)/$(basename "$out")"
test ! -e "$base" && test ! -L "$base"
mkdir -p "$board"
ln -s "$out/feeds" "$base/feeds"
for name in drivers kits patches scripts package configs dts feeds.toml components.toml porting.toml local.toml .cache support tools; do
    if [[ -e device/$name ]]; then ln -s "$PWD/device/$name" "$board/$name"; fi
done
cp device/board.platform.toml "$board/board.toml"
cp device/unixnu.lock "$board/unixnu.lock"
export T733_OFFLINE_BINDINGS=1
opts=(-D "$board" --out "$base" --local-module "soc:sm7325=$PWD/sm7325" -j "${T733_JOBS:-4}")
python3 -B core/unixnu defconfig gts7fewifi_platform_defconfig "${opts[@]}"
work=$(python3 -B core/unixnu status --json "${opts[@]}" | python3 -B -c 'import sys,json;print(json.load(sys.stdin)["output"])')
[[ "$work" = "$base"/* ]]
export T733_RESOLVED_TREE="$work/tree"
python3 -B core/unixnu build kernel "${opts[@]}"
python3 -B - "$work" <<'PY'
from pathlib import Path
import json
import sys
work = Path(sys.argv[1])
lock = json.loads(Path('device/support/patches-21H461.json').read_bytes())
applied = json.loads((work / 'tree/.cache/xnu-patch-selection.json').read_bytes())
assert applied['xnu_commit'] == lock['xnu_commit']
# The platform board omits the final optional early-entry manifest.
early = [Path(line).name for line in Path('device/patches/t733-xnu/early-entry.list').read_text().splitlines()
         if line.strip() and not line.lstrip().startswith('#')]
assert early and lock['patches'][-len(early):] == early
assert [Path(row[0]).name for row in applied['patches']] == lock['patches'][:-len(early)]
for name in ('kernel.macho', 'kernel.json'):
    if (work / 'kernel' / name).stat().st_size == 0:
        raise ValueError('Empty binding input')
print('Checked platform patch selection and binding pair')
PY
dst="$out/board/.cache/inputs/bindings"
test ! -e "$dst" && test ! -L "$dst"
ln -s "$work/kernel" "$dst"

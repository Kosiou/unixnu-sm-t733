"""Inspect the factory ADSP ELF layout without fetching code or selecting a firmware."""
from datetime import datetime, timezone
import json
from pathlib import Path
import re
import struct
import subprocess
import sys

from sensor_board import report

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'rebuild76/stock-config'))
from recovery_config import Recovery


ELF = struct.Struct('<16sHHIIIIIHHHHHH')
PROGRAM = struct.Struct('<IIIIIIII')
GUARD = r"""
set -eu
test "$(cat /proc/sys/kernel/random/boot_id)" = BOOT_ID
test "$(readlink -f /dev/block/by-name/apnhlos)" = /dev/block/sda23
test "$(cat /sys/class/block/sda23/size)" = 327680
dev=$(cat /sys/class/block/sda23/dev)
mnt=/vendor/firmware_mnt
test "$(awk -v d="$dev" -v m="$mnt" '$3==d && $4=="/" && $5==m && $6 ~ /^ro,/ && $(NF-2)=="vfat" {n++} END {print n+0}' /proc/self/mountinfo)" = 1
cd "$mnt/image"
test "$(pwd -P)" = "$mnt/image"
test "$(stat -c %d .)" = "$(stat -c %d "$mnt")"
"""
NAMES = r"""
for f in adsp.mdt adsp2.mdt adsp.b[0-9][0-9] adsp2.b[0-9][0-9]; do
    test -f "$f" || continue
    test "$(readlink -f "$f")" = "$mnt/image/$f"
    test "$(stat -c %d "$f")" = "$(stat -c %d .)"
    printf '%s %s\n' "$f" "$(stat -c %s "$f")"
done
"""


def inventory(device, guard):
    raw = device.shell(guard + NAMES).splitlines()
    files = {}
    for row in raw:
        match = re.fullmatch(r'(adsp2?\.(?:mdt|b\d{2})) ([0-9]{1,9})', row)
        if not match or match[1] in files:
            raise ValueError('ambiguous firmware directory')
        files[match[1]] = int(match[2])
    return files


def layout(device, guard, name, files, bank):
    mdt = name + '.mdt'
    size = files[mdt]
    if not ELF.size <= size <= 65536:
        raise ValueError('invalid MDT length')

    def prefix(length):
        # Only the ELF and program headers. The rest of the MDT and the
        # split firmware contents never leave the read-only partition.
        if not ELF.size <= length <= min(size, ELF.size + 100 * PROGRAM.size):
            raise ValueError('invalid ELF header span')
        device.check()
        cmd = guard + f'''
        test "$(readlink -f {mdt})" = "$mnt/image/{mdt}"
        test "$(stat -c %d {mdt})" = "$(stat -c %d .)"
        test "$(stat -c %s {mdt})" = {size}
        dd if={mdt} bs=1 count={length} 2>/dev/null
        '''
        result = subprocess.run(['adb', '-s', device.serial, 'exec-out', cmd],
                                capture_output=True, timeout=12)
        device.check()
        if result.returncode or len(result.stdout) != length:
            raise ValueError('incomplete ELF metadata')
        return result.stdout

    first = prefix(ELF.size)
    hdr = ELF.unpack(first)
    if (hdr[0][:7] != b'\x7fELF\x01\x01\x01' or hdr[1:4] != (2, 164, 1) or hdr[5] != ELF.size
            or hdr[8:10] != (ELF.size, PROGRAM.size) or not 0 < hdr[10] <= 100):
        raise ValueError('unexpected ADSP ELF32 layout')
    table = prefix(ELF.size + hdr[10] * PROGRAM.size)
    if table[:ELF.size] != first:
        raise ValueError('changed ADSP ELF header')
    load = []
    parts = {}
    for index, entry in enumerate(PROGRAM.iter_unpack(table[ELF.size:])):
        kind, _, _, address, length, reserve, flags, align = entry
        if kind != 1 or (flags >> 24) & 7 == 2 or not reserve:
            continue
        if length > reserve or address + reserve > 1 << 32 or align & (align - 1):
            raise ValueError('invalid loadable extent')
        if length:
            parts[f'{name}.b{index:02d}'] = length
        load.append((address, address + reserve, bool(flags & (1 << 27)), align, length))
    if not load or not parts:
        raise ValueError('no ADSP loadable segments')
    load.sort()
    base = int(bank['base'], 0)
    limit = int(bank['limit_exclusive'], 0)
    movable = [s for s in load if s[2]]
    origin = movable[0][0] if movable else base
    shift = base - origin
    extents = sorted((lo + (shift if relocate else 0), hi + (shift if relocate else 0))
                     for lo, hi, relocate, _, _ in load)
    inside = all(base <= lo < hi <= limit for lo, hi in extents)
    distinct = all(prev[1] <= nxt[0] for prev, nxt in zip(extents, extents[1:]))
    mapped = movable or load
    span = ((max(s[1] for s in mapped) + 4095) & ~4095) - mapped[0][0]
    align = mapped[0][3] if movable else 4096
    unit = 4194304 if align >= 4194304 else 1048576 if align >= 1048576 else 4096
    rounded = (span + unit - 1) & ~(unit - 1)
    entry_in_image = any(s[0] <= hdr[4] < s[1] for s in mapped)
    matched = sum(files.get(key) == value for key, value in parts.items())
    return dict(header_bytes=len(table), mdt_bytes=size, program_headers=hdr[10],
                loadable=len(load), relocatable=len(movable), initialized_parts=len(parts),
                matching_sizes=matched, initialized_bytes=sum(parts.values()),
                zero_fill_bytes=sum(s[1] - s[0] - s[4] for s in load),
                span=span, rounded_span=rounded, reserved_bytes=limit - base,
                extents_inside=inside, disjoint=distinct, entry_in_image=entry_in_image,
                fits=inside and distinct and entry_in_image and rounded <= limit - base and matched == len(parts))


def read_live():
    facts = report()['adsp']
    bank = facts['reservations']['pil_adsp_mem']
    device = Recovery()
    guard = GUARD.replace('BOOT_ID', device.boot)
    device.check()
    files = inventory(device, guard)
    images = {key: layout(device, guard, key, files, bank)
              for key in ('adsp', 'adsp2') if key + '.mdt' in files}
    if not images or inventory(device, guard) != files:
        raise ValueError('missing or changed ADSP inventory')
    device.check()
    return dict(utc=datetime.now(timezone.utc).isoformat(), read_only_mount=True,
                bank=bank, images=images, selected=None, load_attempted=False)


if __name__ == '__main__':
    try:
        print(json.dumps(read_live(), indent=2))
    except Exception as error:
        raise SystemExit('Firmware layout unavailable: ' + type(error).__name__) from None

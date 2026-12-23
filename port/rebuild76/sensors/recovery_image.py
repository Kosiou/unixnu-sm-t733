"""Save the paired tablet's selected stock ADSP files for private builds."""
from datetime import datetime, timezone
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

from adsp_image import BODY, MDT, PRIVATE, ROOT, describe, read_private
from recovery_adsp import GUARD, Recovery, inventory


def collect():
    sel = json.loads((ROOT / 'logs/wpss68-live-recovery_variant.json').read_bytes())
    if (sel['matching_properties'] != 14 or sel['overlays'] != 3 or
            not sel['dedicated_cell'] or sel['selected'] != 'adsp' or not sel['selected_mdt_present']):
        raise ValueError('missing stock selection evidence')
    dest = PRIVATE
    if dest.exists() or dest.is_symlink() or dest.resolve() != dest:
        raise ValueError('destination is present or indirect')
    device = Recovery()
    guard = GUARD.replace('BOOT_ID', device.boot)
    device.check()
    before = inventory(device, guard)
    if before.get('adsp.mdt') != MDT or any(name.startswith('adsp2.') for name in before):
        raise ValueError('changed inventory')

    def fetch(files):
        # Restrict names and verify the paired session, mount, device number,
        # file type, canonical parent and size before copying each file.
        command = guard
        for name, n in files.items():
            if (not re.fullmatch(r'adsp\.(?:mdt|b(?:0[2-9]|[12]\d|3[0-5]))', name)
                    or before.get(name) != n or not 0 < n <= BODY):
                raise ValueError('unexpected split input')
            command += f'''
test -f {name}
test ! -L {name}
test "$(readlink -f {name})" = "$mnt/image/{name}"
test "$(stat -c %d {name})" = "$(stat -c %d .)"
test "$(stat -c %s {name})" = {n}
cat {name}
'''
        device.check()
        result = subprocess.run(['adb', '-s', device.serial, 'exec-out', command],
                                timeout=45, capture_output=True)
        device.check()
        if result.returncode or result.stderr or len(result.stdout) != sum(files.values()):
            raise ValueError('incomplete factory input')
        return result.stdout

    mdt = fetch({'adsp.mdt': MDT})
    files, layout = describe(mdt)
    if any(before.get(k) != size for k, size in files.items()):
        raise ValueError('inconsistent split inventory')
    names = list(files)
    dest.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        folder = Path(tmp) / 'image'
        folder.mkdir(mode=0o700)
        (folder / 'adsp.mdt').write_bytes(mdt)
        for start in range(0, len(names), 8):
            group = {k: files[k] for k in names[start:start+8]}
            data = fetch(group)
            pos = 0
            for name, size in group.items():
                (folder / name).write_bytes(data[pos:pos+size])
                pos += size
        if inventory(device, guard) != before:
            raise ValueError('changed inventory')
        device.check()
        packed, facts = read_private(folder)
        if (len(packed) != MDT + BODY or facts != layout or
                dest.exists() or dest.is_symlink() or dest.resolve() != dest):
            raise ValueError('private staging refused')
        folder.rename(dest)
    return dict(utc=datetime.now(timezone.utc).isoformat(), name='adsp', layout=layout,
                stock_mount_read_only=True, firmware_started=False, tablet_written=False)


if __name__ == '__main__':
    if sys.argv[1:] or not __debug__:
        raise SystemExit('No options permitted')
    os.umask(0o077)
    try:
        print(json.dumps(collect(), indent=2))
    except (ValueError, OSError, RuntimeError, subprocess.SubprocessError) as exc:
        note = str(exc) if isinstance(exc, ValueError) and type(exc) is ValueError else type(exc).__name__
        raise SystemExit('Stock image unavailable: ' + note) from None

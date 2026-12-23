"""Read owner-local pins. Never derive expected values from the connected tablet."""
from pathlib import Path
import json
import os
import re
import stat

ROOT = Path(__file__).resolve().parent
PRIVATE = ROOT / 'private'


def secure(path, directory=False):
    info = path.lstat()
    check = stat.S_ISDIR if directory else stat.S_ISREG
    if (not check(info.st_mode) or info.st_uid != os.getuid() or info.st_mode & 0o077
            or not directory and info.st_nlink != 1):
        raise ValueError('Unsafe owner-local pairing file')


def pin(name):
    secure(PRIVATE, True)
    path = PRIVATE / 'pairing.json'
    secure(path)
    value = json.loads(path.read_bytes()).get(name)
    if not isinstance(value, str) or not re.fullmatch('[0-9a-f]{64}', value):
        raise ValueError('Missing or invalid owner-local pin for ' + name)
    return value


def usb_port():
    secure(PRIVATE, True)
    path = PRIVATE / 'pairing.json'
    secure(path)
    value = json.loads(path.read_bytes()).get('usb_port')
    if not isinstance(value, str) or not re.fullmatch(r'[0-9]+-[0-9]+(?:\.[0-9]+)*', value):
        raise ValueError('Missing or invalid physical USB port')
    return value


if __name__ == '__main__':
    import sys
    if len(sys.argv) != 2 or sys.stdout.isatty():
        raise SystemExit('Supply a pin name from a local script')
    print(pin(sys.argv[1]))

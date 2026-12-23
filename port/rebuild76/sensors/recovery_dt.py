"""Compare fixed, board-specific DT field lists in one paired T733 recovery session."""
from datetime import datetime, timezone
from pathlib import Path
import re
import runpy
import shlex
import subprocess

ROOT = Path(__file__).resolve().parents[2]


def stock_fields(properties):
    expected = {}
    for node, fields in properties.items():
        for prop in fields.split():
            values = set()
            for i in range(3):
                path = ROOT / f'work/pen-refs/board{i}.dtb'
                raw = subprocess.check_output(['fdtget', '-t', 'bx', path, node, prop])
                values.add(bytes(int(val, 16) for val in raw.split()))
            if len(values) != 1:
                raise ValueError(f'overlays differ at {node}/{prop}')
            expected[f'{node}/{prop}'] = values.pop()
    return expected


def compare_live(expected, command, allowed):
    twrp = runpy.run_path(str(ROOT / 'twrp-usb.py'))
    target = twrp['target']
    serial, port = target()
    device = (port / 'devnum').read_text()
    if port.name != twrp['pairing']['usb_port']():
        raise RuntimeError('Unexpected recovery USB port')

    def shell(cmd):
        return twrp['adb']('-s', serial, 'shell', cmd, timeout=12)

    boot = shell(twrp['BOOT_ID'])
    if not re.fullmatch(r'[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}', boot):
        raise RuntimeError('Recovery session unknown')
    if shell('getprop ro.bootloader') != 'T733XXS9DYF1' or shell('getprop ro.twrp.version') != '3.7.1_12-2':
        raise RuntimeError('Unexpected recovery or bootloader')
    different = []
    for node, wanted in expected.items():
        if (not re.fullmatch(r'(?:/[a-zA-Z0-9_.,@+-]+)+/#?[a-zA-Z0-9_.,@+-]+', node)
                or '..' in node):
            raise RuntimeError('Invalid DT property')
        path = shlex.quote('/sys/firmware/devicetree/base' + node)
        raw = shell(f'test -r {path} && od -An -v -tx1 {path}')
        if bytes.fromhex(raw) != wanted:
            different.append(node)
    labels = {}
    for line in shell(command).splitlines():
        if not re.fullmatch(allowed, line):
            raise RuntimeError('Unknown label')
        key, value = line.split('=')
        if key in labels:
            raise RuntimeError('Ambiguous label')
        labels[key] = value
    if boot != shell(twrp['BOOT_ID']) or target() != (serial, port) or (port / 'devnum').read_text() != device:
        raise RuntimeError('Changed recovery session')
    return dict(utc=datetime.now(timezone.utc).isoformat(), properties=len(expected),
                different=different, labels=labels)

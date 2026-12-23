"""Summarize the T733 factory audio routes and Bluetooth declarations, with no mount."""
import argparse
import ctypes as ct
from datetime import datetime, timezone
import json
from pathlib import Path
import re
import runpy
import subprocess
import tempfile

from fields import bt_hal, describe, select

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
TWRP = runpy.run_path(str(ROOT / 'twrp-usb.py'))
VOLUMES = {'vendor': 1434193920, 'odm': 4349952}
FETCH = ct.CFUNCTYPE(ct.c_int, ct.c_uint64, ct.c_uint, ct.c_void_p)
VISIT = ct.CFUNCTYPE(ct.c_int, ct.c_char_p, ct.c_void_p, ct.c_uint)
BLOCK = 4096


def library(directory, *, transport=False, sensors=False, protocol=False, audio=False):
    if sum((transport, sensors, protocol, audio)) > 1:
        raise ValueError('Select one configuration group')
    path = Path(directory) / 'factoryfs.so'
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-O2', '-fPIC', '-shared',
                    *(['-DT733_QTI_TRANSPORT'] if transport else []),
                    *(['-DT733_SENSOR_STARTUP'] if sensors else []),
                    *(['-DT733_SENSOR_PROTOCOL'] if protocol else []),
                    *(['-DT733_AUDIO_ROUTES'] if audio else []),
                    HERE / 'FactoryFs.c', '-lext2fs', '-o', path], check=True)
    read = ct.CDLL(str(path)).factory_read
    read.argtypes = (FETCH, VISIT, ct.c_uint64)
    read.restype = ct.c_int
    return read


class Recovery:
    def __init__(self):
        self.serial, self.port = TWRP['target']()
        if self.port.name != TWRP['pairing']['usb_port']():
            raise RuntimeError('Wrong recovery USB port')
        self.number = (self.port / 'devnum').read_text()
        self.boot = self.shell(TWRP['BOOT_ID'])
        if not re.fullmatch(r'[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}', self.boot):
            raise RuntimeError('Invalid recovery session')
        if self.shell('getprop ro.bootloader') != 'T733XXS9DYF1' or self.shell(
                'getprop ro.twrp.version') != '3.7.1_12-2':
            raise RuntimeError('Wrong recovery version')

    def shell(self, cmd):
        return TWRP['adb']('-s', self.serial, 'shell', cmd, timeout=12)

    def check(self):
        if ((self.serial, self.port) != TWRP['target']() or self.shell(TWRP['BOOT_ID']) != self.boot
                or (self.port / 'devnum').read_text() != self.number):
            raise RuntimeError('Recovery session changed')

    def volume(self, name):
        size = VOLUMES[name]
        self.check()
        node = self.shell(f'readlink -f /dev/block/mapper/{name}')
        if not re.fullmatch(r'/dev/block/dm-[0-9]+', node):
            raise RuntimeError('Missing factory mapping')
        sys = '/sys/class/block/' + node.rsplit('/', 1)[1]
        guard = (f'test "$(cat /proc/sys/kernel/random/boot_id)" = {self.boot} && '
                 f'test "$(readlink -f /dev/block/mapper/{name})" = {node} && '
                 f'test "$(cat {sys}/dm/name)" = {name} && '
                 f'test "$(cat {sys}/size)" = {size // 512} && '
                 f'test "$(ls -A {sys}/slaves)" = sda26 && '
                 f'test "$(readlink -f /dev/block/by-name/super)" = /dev/block/sda26 && '
                 f'test -b {node} && ')
        if self.shell(guard + 'echo mapped') != 'mapped':
            raise RuntimeError('Unexpected factory layout')

        def fetch(first, count):
            if first < 0 or not 1 <= count <= 17 or (first + count) * BLOCK > size:
                raise RuntimeError('Invalid block extent')
            if (self.port / 'devnum').read_text() != self.number:
                raise RuntimeError('Disconnected')
            cmd = guard + f'dd if={node} bs={BLOCK} skip={first} count={count} 2>/dev/null'
            result = subprocess.run(['adb', '-s', self.serial, 'exec-out', cmd],
                                    capture_output=True, timeout=12)
            if result.returncode or len(result.stdout) != count * BLOCK:
                raise RuntimeError('Incomplete factory block read')
            return result.stdout
        return fetch


def inspect(read, recovery, name, *, transport=False, sensors=False, protocol=False, audio=False):
    if audio:
        if transport or sensors or protocol or name != 'vendor':
            raise ValueError('Expected just the vendor audio routes')
        from audio_routes import select_audio as choose, audio_report as extract
    elif sensors or protocol:
        if transport or sensors == protocol or name != 'vendor':
            raise ValueError('Expected just the vendor sensor group')
        if protocol:
            from sensor_protocol import select_protocol as choose, protocol_report as extract
        else:
            from sensor_fields import select_sensor as choose, sensor_report as extract
    else:
        choose = select
        extract = describe
    size = VOLUMES[name]
    if size % BLOCK:
        raise RuntimeError('Unaligned factory volume')
    load = recovery.volume(name)
    cache, files, errors = {}, {}, []
    requests = 0

    @FETCH
    def fetch(offset, count, target):
        nonlocal requests
        try:
            if errors or not 0 < count <= 65536 or offset + count > size:
                raise ValueError()
            a, skip = divmod(offset, BLOCK)
            end = (offset + count + BLOCK - 1) // BLOCK
            i = a
            while i < end:
                if i in cache:
                    i += 1
                    continue
                start = i
                while i < end and i not in cache:
                    i += 1
                if len(cache) + i - start > 4096 or requests >= 4096:
                    raise ValueError()
                requests += 1
                data = load(start, i - start)
                for j in range(i - start):
                    cache[start + j] = data[j * BLOCK:(j + 1) * BLOCK]
            raw = b''.join(cache[j] for j in range(a, end))[skip:skip + count]
            if len(raw) != count:
                raise ValueError()
            ct.memmove(target, raw, count)
            return 1
        except BaseException:
            errors.append('block')
            return 0

    @VISIT
    def visit(raw, buf, count):
        try:
            if errors:
                return -1
            if not raw.isascii():
                return 0
            path = raw.decode('ascii')
            kind = choose(path)
            if transport and (kind != 'bt_hal' or path not in {
                    'lib/hw/android.hardware.bluetooth@1.0-impl-qti.so',
                    'lib64/hw/android.hardware.bluetooth@1.0-impl-qti.so',
                    'bin/hw/android.hardware.bluetooth@1.0-service-qti'}):
                return 0
            if kind is None:
                return 0
            if not buf and not count:
                if path in files or len(files) >= 128:
                    raise ValueError()
                files[path] = dict(kind=kind)
                return int(kind != 'listed')
            if not buf:
                files[path]['skipped'] = 'not_regular_or_size'
            elif transport:
                files[path].update(bt_hal(ct.string_at(buf, count), transport=True))
            else:
                files[path].update(extract(kind, ct.string_at(buf, count)))
            return 0
        except BaseException:
            errors.append('field')
            return -1

    status = read(fetch, visit, size)
    recovery.check()
    if status or errors:
        raise RuntimeError(f'{name} input incomplete ({status}, {errors[:1]})')
    return dict(requests=requests, fetched_bytes=len(cache) * BLOCK, files=files)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--transport-only', action='store_true',
                      help='only classify static QTI HAL indicators in vendor')
    mode.add_argument('--sensors-only', action='store_true',
                      help='only classify the vendor sensing service and registry dependencies')
    mode.add_argument('--sensor-protocol', action='store_true',
                      help='only summarize SSC metadata schemas and static init prerequisites')
    mode.add_argument('--audio-routes', action='store_true',
                      help='only resolve fixed speaker paths, mixer controls and policy profiles')
    args = parser.parse_args()
    options = dict(transport=args.transport_only, sensors=args.sensors_only,
                   protocol=args.sensor_protocol, audio=args.audio_routes)
    with tempfile.TemporaryDirectory(prefix='factory-', dir=ROOT / 'work') as directory:
        read = library(directory, **options)
        recovery = Recovery()
        names = ('vendor',) if any(options.values()) else VOLUMES
        results = {name: inspect(read, recovery, name, **options) for name in names}
        recovery.check()
        scope = (dict(playback_verified=False, active_route_verified=False) if args.audio_routes else
                 dict(sensor_registration_verified=False) if args.sensors_only or args.sensor_protocol else
                 dict(hci_transport_verified=False, playback_verified=False))
        print(json.dumps(dict(utc=datetime.now(timezone.utc).isoformat(), **results, **scope),
                         indent=2, sort_keys=True))


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('Assertions required')
    try:
        main()
    except (RuntimeError, OSError, subprocess.SubprocessError) as exc:
        # Never print command arguments containing the ADB serial or session UUID.
        raise SystemExit(str(exc) if isinstance(exc, RuntimeError) else 'Factory read stopped')

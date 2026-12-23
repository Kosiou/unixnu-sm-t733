"""Read a single console capture. Never use the absence of errors as proof of swap I/O."""
from pathlib import Path
import re
import sys

from radio_versions import RADIO


def inspect(data):
    data = data.replace(b'\r\n', b'\n')

    def single(pattern, marker):
        match = re.search(pattern, data)
        if not match or data.count(marker) != 1:
            raise ValueError('Missing or ambiguous boot markers')
        return match

    build = single(rb't733-build=76b-wpss([0-9]{2})(?=[ \n\0])', b't733-build=')
    version = int(build[1])
    ready = single(rb'(?m)^VM Swap Subsystem is ON\n', b'VM Swap Subsystem is ')
    mount = single(rb'\bdisk1s1 mount-complete volume Data(?:, requested by: init \(pid 1\)[^\n\0]*)?\n',
                   b'disk1s1 mount-complete volume Data')
    init = single(rb'NativeProcess: exec-success pid=1 name=launchd\b[^\n\0]*\n',
                  b'NativeProcess: exec-success pid=1 name=launchd')
    desktop = re.search(rb'NativeProcess: exec-success pid=[1-9][0-9]* name=SpringBoard\b[^\n\0]*\n', data)
    if (version not in RADIO or not desktop or
            not ready.start() < mount.start() < init.start() < desktop.start()):
        raise ValueError('Incomplete boot or unexpected mount order')

    def failures(section):
        opened = re.findall(rb'(?m)^Failed to open swap file ([0-9]{1,4})\n', section)
        created = re.findall(rb'(?m)^vm_swap_create_file failed @ ([0-9]{1,10}) secs\n', section)
        if (len(opened) != section.count(b'Failed to open swap file') or
                len(created) != section.count(b'vm_swap_create_file failed')):
            raise ValueError('Incomplete swap error record')
        return dict(open_errors=len(opened), readonly=opened.count(b'30'), create_errors=len(created),
                    first_failure_seconds=int(created[0]) if created else None)

    return dict(version=version, before_data=failures(data[:mount.start()]),
                after_data=failures(data[mount.end():]))


if __name__ == '__main__':
    if len(sys.argv) != 2 or not re.fullmatch(r't733-[0-9]{8}T[0-9]{6}\.[0-9]{6}Z\.raw', sys.argv[1]):
        raise SystemExit('Usage: review_swap.py t733-TIMESTAMP.raw')
    path = Path(__file__).resolve().parents[2] / 'logs/t733-console' / sys.argv[1]
    if not path.is_file() or path.is_symlink():
        raise SystemExit('Expected a local capture')
    try:
        print('Observed errors only.', inspect(path.read_bytes()))
    except ValueError as error:
        raise SystemExit(str(error))

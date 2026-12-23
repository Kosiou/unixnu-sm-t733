"""Summarize selected service lifetimes in one passive session. No serial I/O."""
from bisect import bisect_left
from collections import Counter
from datetime import datetime
import argparse
import json
from pathlib import Path
import re
import runpy
from statistics import median

ROOT = Path(__file__).resolve().parents[2]
SERVICES = (b'launchd', b'SpringBoard', b'backboardd', b'configd', b'wifid',
            b'gamed', b'CommCenter', b'bluetoothd', b'mediaserverd', b'audiomxd',
            b'coreaudiod', b'coremotiond', b'locationd')
EVENT = re.compile(rb'NativeProcess: (exec-success|exception|exit-kind|exit) pid=(\d+) name=(' +
                   b'|'.join(map(re.escape, SERVICES)) + rb')(?=\s|\x00)([^\n\r\x00]*)(?=[\r\n\x00])')


def summarize(name):
    blocks = []
    session = runpy.run_path(str(ROOT / 't733-usb-status.py'))['passive_session'](name, blocks=blocks)
    data = session.data
    version = re.findall(rb'\bt733-build=76b-wpss(\d{2})(?=[\s\x00])', data)
    if len(version) != 1 or data.count(b't733-build=') != 1:
        raise ValueError('Expected one identified build')
    active, exit_kinds, retired = {}, {}, set()
    stats = {s: Counter() for s in SERVICES}
    starts = {s: [] for s in SERVICES}
    for event in EVENT.finditer(data):
        kind, pid, service, tail = event.groups()
        totals = stats[service]
        key = (pid, service)
        if kind == b'exec-success':
            if key in active:
                totals['repeat_exec_without_exit'] += 1
            retired.discard(key)
            exit_kinds.pop(key, None)
            active[key] = 0
            block = bisect_left(blocks, event.end() + 1, key=lambda pair: pair[0])
            starts[service].append(datetime.fromisoformat(blocks[block][1]))
        elif kind == b'exit-kind':
            exit_kinds[key] = tail.strip()
        elif kind == b'exception' and key in retired:
            # proc_prepareexit may be logged while other threads still run.
            totals['exception_after_exit_record'] += 1
        elif kind == b'exit' and exit_kinds.get(key) == b'kind=shadow-retire':
            totals['shadow_retire'] += 1
            exit_kinds.pop(key)
        elif key not in active:
            totals['unmatched_' + kind.decode()] += 1
        elif kind == b'exception':
            active[key] += 1
            totals['exception_records'] += 1
        else:
            had_exception = active.pop(key) != 0
            retired.add(key)
            if exit_kinds.pop(key, None) != b'kind=process-exit':
                totals['exit_kind_unconfirmed'] += 1
            result = re.match(rb' status=(\d+) signal=(\d+)\b', tail)
            if not result:
                totals['exit_unknown'] += 1
            elif int(result[1]) or int(result[2]):
                totals['exit_nonzero'] += 1
            else:
                totals['exit_zero'] += 1
                if had_exception:
                    totals['exit_zero_after_exception'] += 1
    summary = {}
    for service in SERVICES:
        points = starts[service]
        timing = [(b - a).total_seconds() for a, b in zip(points, points[1:])]
        summary[service.decode()] = dict(exec_count=len(points), **stats[service],
            no_exit_observed=sum(s == service for pid, s in active),
            median_exec_interval_s=round(median(timing), 3) if timing and min(timing) >= 0 else None)
    return dict(capture=name, version=int(version[0]), received=len(data), closed=session.closed,
                panic_or_init_fault=any(k in data for k in (b'panic(cpu', b'T733 PANIC',
                        b'initproc exited', b'NativeProcess: exception pid=1 name=launchd ')),
                services=summary)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('captures', nargs='+', help='basenames in logs/t733-console')
    print(json.dumps([summarize(name) for name in parser.parse_args().captures], indent=2))

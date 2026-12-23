"""Decode one T733 queue summary inside an already bounded command window."""
import re

PREFIX = b'NativeUfs: snapshot='
BUSY = b'NativeUfs: snapshot queue-lock-busy'
LEGACY = (b'NativeUfs: submitted=', b'NativeUfs: queue-us=')
END = rb'(?=[\r\n\0])'
TAIL = rb'NativeUfs: snapshot=[1-9][0-9]{0,19} part=4/4 [^\r\n\0]{1,209}'
OLD_TAIL = rb'NativeUfs: queue-us=[^\r\n\0]+'
PART = re.compile(rb'NativeUfs: snapshot=([1-9][0-9]{0,19}) part=([1-4])/4 ([^\r\n\0]+)' + END)
FIELDS = (
    'submitted completed failed read-bytes write-bytes power',
    'slots normal occupied active peak-active IRQ queue-us hardware-us',
    'admission-timeouts command-timeouts aborted abort-failures lun-resets',
    'offline barrier recovering write-error failure-IS failure-DB HCE-after-stop interrupts',
)
HEX = {'failure-IS', 'failure-DB', 'HCE-after-stop'}
FLAGS = {'IRQ', 'offline', 'barrier', 'recovering', 'write-error'}
ERRORS = ('failed', *FIELDS[2].split(), *FIELDS[3].split()[:-1])
TOTALS = ('submitted', 'completed', 'failed', 'read-bytes', 'write-bytes', 'interrupts',
          'queue-us', 'hardware-us', *FIELDS[2].split())


def busy_only(data):
    """Only the explicit lock refusal ends a query without any queue data."""
    return (data.count(b'NativeUfs:') == 1 and data.count(BUSY) == 1
            and re.search(re.escape(BUSY) + END, data) is not None)


def fields(line, names):
    items = line.split(b' ')
    if len(items) != len(names.split()):
        raise ValueError('Incorrect UFS field count')
    out = {}
    for name, token in zip(names.split(), items):
        key, _, value = token.partition(b'=')
        pattern = rb'(?:0|[1-9a-f][0-9a-f]{0,7})' if name in HEX else rb'(?:0|[1-9][0-9]{0,19})'
        if key != name.encode() or not re.fullmatch(pattern, value):
            raise ValueError('Invalid UFS field ' + name)
        n = int(value, 16 if name in HEX else 10)
        if n >= 1 << 64 or (name in FLAGS and n > 1):
            raise ValueError('Invalid UFS counter range')
        out[name] = n
    return out


def decode(data, version):
    """Require all parts, in order, without intervening partial or second reports."""
    if BUSY in data or b'NativeUfs: runtime queue not installed' in data:
        raise ValueError('No UFS queue snapshot')
    row = {}
    if version >= 50:
        parts = list(PART.finditer(data))
        if (data.count(PREFIX) != 4 or len(parts) != 4 or any(v in data for v in LEGACY)
                or len({m[1] for m in parts}) != 1 or int(parts[0][1]) >= 1 << 64):
            raise ValueError('Incomplete, mixed or duplicate UFS report')
        row['sequence'] = int(parts[0][1])
        for index, match in enumerate(parts):
            if int(match[2]) != index + 1 or len(match[0]) + 1 >= 240:
                raise ValueError('Reordered or oversized UFS report')
            row.update(fields(match[3], FIELDS[index]))
    else:
        if (PREFIX in data or any(data.count(key) != 1 for key in LEGACY)
                or data.index(LEGACY[0]) >= data.index(LEGACY[1])):
            raise ValueError('Missing or ambiguous legacy UFS report')
        for key, names in zip(LEGACY, (
            'submitted completed failed read-bytes write-bytes slots normal occupied active peak-active IRQ interrupts',
            'queue-us hardware-us ' + FIELDS[2] + ' ' + FIELDS[3].removesuffix(' interrupts'),
        )):
            match = re.match(rb'NativeUfs: ([^\r\n\0]{1,243})' + END, data[data.index(key):])
            if not match:
                raise ValueError('Truncated legacy UFS report')
            row.update(fields(match[1], names))
    if (not 1 <= row['normal'] < row['slots'] <= 32
            or not row['active'] <= row['occupied'] <= row['normal']
            or not row['active'] <= row['peak-active'] <= row['normal']
            or row.get('power', 0) > 6):
        raise ValueError('Invalid UFS queue geometry')
    row['balanced'] = row['submitted'] == row['completed'] + row['active']
    row['healthy'] = row['balanced'] and not row.get('power', 0) and not any(row[k] for k in ERRORS)
    return row


def history(data, commands, closed, version):
    """Never expose active slot owners, addresses or free-form console data."""
    records = []
    previous = pending = None
    for index, command in enumerate(commands):
        last = index == len(commands) - 1
        stop = len(data) if last else commands[index + 1].offset
        chunk = data[command.offset:stop]
        markers = any(k in chunk for k in (*LEGACY, PREFIX, BUSY))
        if command.name not in ('ufs', 'status'):
            if markers:
                raise ValueError('UFS snapshot outside status or ufs command')
            continue
        point = dict(command=command.name, offset=command.offset, time=command.time.isoformat())
        if BUSY in chunk:
            if (chunk.count(BUSY) != 1 or any(k in chunk for k in (*LEGACY, PREFIX))
                    or not re.search(BUSY + END, chunk)):
                raise ValueError('Ambiguous busy UFS snapshot')
            records.append(dict(**point, busy=True))
            continue
        if last and not closed and not re.search((TAIL if version >= 50 else OLD_TAIL) + END, chunk):
            pending = point
            break
        row = decode(chunk, version)
        if previous is not None:
            if version >= 50 and row['sequence'] != (previous['sequence'] % ((1 << 64) - 1)) + 1:
                raise ValueError('Discontinuous UFS snapshot sequence')
            delta = {k: row[k] - previous[k] for k in TOTALS}
            if min(delta.values()) < 0:
                raise ValueError('UFS counters moved backwards')
            point['delta'] = delta
        records.append(dict(**point, **row))
        previous = row
    return dict(records=records, pending=pending)

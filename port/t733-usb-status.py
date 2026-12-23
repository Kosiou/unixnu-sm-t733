#!/usr/bin/env python3
"""Observe USB stages on the T733 cable without opening a serial port or toggling DTR."""
import argparse
from bisect import bisect_left
from collections import namedtuple
import datetime
import json
import os
from pathlib import Path
import re
import sys
import time

ROOT = Path(__file__).resolve().parent
Command = namedtuple("Command", "offset name time")
Session = namedtuple("Session", "data commands closed first_receive_ms")
STATUS = re.compile(rb"T733 DEBUG: T733DBG001 events=\d+ tx=(\d+) rx=(\d+) log=(\d+) "
                    rb"dropped=(\d+) overwritten=(\d+) resets=(\d+)(?=[\r\n\0])")
PONG = re.compile(rb"T733 DEBUG: pong T733DBG001(?=[\r\n\0])")
USB = re.compile(rb"T733 USB: recoveries=(\d+) failures=(\d+) last_event=[0-9a-fA-F]{8} "
                 rb"failure_event=[0-9a-fA-F]{8} last_failure=[^\r\n\0]{1,80} "
                 rb"DCTL=[0-9a-fA-F]{8} DSTS=[0-9a-fA-F]{8}(?=[\r\n\0])")
CDC = re.compile(rb"T733 CDC: done=(\d+) pending=(\d+) residual=(\d+) uncertain=(\d+) "
                 rb"skipped=(\d+) cursor=(\d+) replays=(\d+)(?=[\r\n\0])")
SERIAL_MARK = re.compile(rb"T733 (?:DEBUG: T733DBG001|USB: recoveries=|CDC:)")
ECM = re.compile(rb"T733 ECM: alt=\d+ filter=[0-9a-fA-F]+ tx=\d+ rx=\d+ dropped=\d+(?=[\r\n\0])")
QUEUE = re.compile(rb"NativeUfs: (snapshot queue-lock-busy|queue-us=\d+ [^\r\n\0]{1,207} HCE-after-stop=\d+)(?=[\r\n\0])")
DISPLAY = re.compile(rb"T733 display: snapshot (unavailable ready=\d+|ready=\d+ awake=\d+ brightness=\d+ applied=\d+ boost=\d+)(?=[\r\n\0])")
BLANK = re.compile(rb"T733 display: blank=([01]) epoch=(\d{1,10}) awake=([01]) level=(\d{1,3}) "
                   rb"boost=([01]) gated=([01]) result=(-?\d{1,10}) applied=(\d{1,10}) "
                   rb"latch=([01]) deferred=(\d{1,10}) attempts=([0-3]) stale=([01])(?=[\r\n\0])")
GATE = re.compile(rb"T733 display: blank epoch=(\d{1,10}) gated=([01]) requested=([01]) "
                  rb"latch=([01]) deferred=(\d{1,10})(?=[\r\n\0])")
DISPLAY_BUS = re.compile(rb"NativeGeniI2c: engine=a88000 (?:busy|gpio=([01]) bus-hz=(\d+) "
                         rb"transactions=(\d+) errors=(\d+) irq=([a-fA-F0-9]+) "
                         rb"status=([a-fA-F0-9]+) offline=([01]))(?=[\r\n\0])")
TLMM = re.compile(rb"T733 TLMM: summary=\d+ unowned=\d+(?=[\r\n\0])")
GPU_BEGIN = re.compile(rb"NativeAdrenoMetal: begin published=\d+ trace=\d+ rows_seq=\d+(?=[\r\n\0])")
GPU_END = re.compile(rb"NativeAdrenoMetal: end(?=[\r\n\0])")


def compare_retained(data):
    """Compare the collector with the already decoded, same-release BootLog."""
    tags = re.findall(rb"\bt733-build=76b-(wpss[0-9]{2})(?=[\s\0])", data)
    if len(tags) != 1:
        return None
    tag = tags[0].decode()
    report = ROOT / "logs" / (tag + "-retained.log")
    if not report.is_file():
        return None
    capture = re.match(r"Private capture (last-boot-[0-9a-f]{16})\n", report.read_text())
    if not capture:
        raise ValueError("no retained boot ID")
    folder = report.parent / capture[1]
    meta = json.loads((folder / "header.json").read_bytes())
    count = meta["slots_written"]
    if (meta["magic"] != "SHLOG001" or meta["version"] != 1 or meta["tag"] != "76b-" + tag or
            meta["boot_id"] != int(capture[1][-16:], 16) or meta["write_errors"] or
            meta["gpt_open"] or meta["gpt_last"] or not 0 < count <= 0xffffffff or
            meta["rounds"] != count or meta["state"] != 2 or meta["slot_count"] != 509):
        raise ValueError("inconsistent retained boot")
    first = max(0, count - meta["slot_count"])
    # decode-boot-log.py appends one LF after every unpadded slot.
    records = (folder / "console.txt").read_bytes()
    header = re.compile(rb"(?:\A|\n)#slot (\d+) t=(\d+)s tag=76b-" + tags[0] + rb"\n\[console\]\n")
    slots = list(header.finditer(records))
    if (not header.match(records) or not records.endswith(b"\n") or
            [int(m[1]) for m in slots] != list(range(first, count))):
        raise ValueError("incomplete retained slot sequence")
    times = [int(m[2]) for m in slots]
    if times != sorted(times) or times[-1] != meta["uptime_s"]:
        raise ValueError("inconsistent retained slot times")
    stream = header.sub(b"", records).removesuffix(b"\n")
    if first:
        # The oldest remaining slot has no absolute byte cursor. Align
        # only a unique 4 KiB prefix and compare the shared interval.
        # Never infer the missing beginning from a successful tail match.
        result = dict(boot_start_overwritten=True, first_slot=first,
                      retained_bytes=len(stream))
        anchor = stream[:4096]
        start = data.find(anchor)
        if (len(anchor) < 4096 or start < 0 or data.find(anchor, start + 1) >= 0
                or stream.find(anchor, 1) >= 0):
            return dict(result, unique_overlap=False)
        size = min(len(stream), len(data) - start)
        return dict(result, capture_offset=start, compared_bytes=size,
                    overlap_matches=data[start:start + size] == stream[:size],
                    through_capture_end=start + size == len(data))
    anchor = data[:4096]
    start = stream.find(anchor)
    if (not stream.startswith(b"Darwin Kernel Version ") or len(anchor) < 4096
            or start < 0 or stream.find(anchor, start + 1) >= 0):
        return {"unique_start": False}
    match = stream.startswith(data, start)
    return dict(start_offset=start, full_capture_matches=match, retained_bytes=len(stream))


def passive_session(name, *, blocks=None):
    """Read a contiguous prefix of a single capture, bounded by collector events."""
    if not re.fullmatch(r"t733-[0-9]{8}T[0-9]{6}\.[0-9]{6}Z\.raw", name):
        raise ValueError("expected a capture basename")
    base = ROOT / "logs/t733-console"
    path = base / name
    if not path.is_file() or path.is_symlink():
        raise ValueError("missing local capture")
    started = ended = first = None
    commands = []
    received = 0
    with (base / "events.jsonl").open() as events:
        for line in events:
            # The active collector may still be appending its last event.
            if not line.endswith("\n"):
                break
            if name not in line:
                continue
            event = json.loads(line)
            if event.get("file") not in (name, str(path)):
                continue
            kind = event["event"]
            if kind == "connected":
                if started or event["serial"] != "T733DBG001":
                    raise ValueError("multiple connections or wrong device")
                started = datetime.datetime.fromisoformat(event["time"])
                continue
            if not started or ended:
                raise ValueError("unexpected session boundary")
            if kind == "disconnected":
                if received != event["bytes"]:
                    raise ValueError("incorrect final byte count")
                ended = True
                continue
            if type(event["offset"]) is not int or event["offset"] != received:
                raise ValueError("discontinuous collector offsets")
            if kind == "command":
                stamp = datetime.datetime.fromisoformat(event["time"])
                if stamp.utcoffset() is None:
                    raise ValueError("command has no time zone")
                commands.append(Command(received, event["command"], stamp))
            elif kind == "receive" and type(event["size"]) is int and event["size"] > 0:
                if not first:
                    first = datetime.datetime.fromisoformat(event["time"])
                received += event["size"]
                if blocks is not None:
                    blocks.append((received, event["time"]))
            else:
                raise ValueError("unexpected collector event")
    if not first:
        raise ValueError("no receive events")
    # The running collector can append after we read its last complete event.
    with path.open("rb") as raw:
        data = raw.read(received)
        if len(data) != received or (ended and raw.read(1)):
            raise ValueError("file length does not match the event log")
    if b"T733 DEBUG: replay retained" in data or any(c.name == "replay" for c in commands):
        raise ValueError("replayed output cannot be compared to the boot log")
    return Session(data, commands, bool(ended), round((first-started).total_seconds()*1000, 2))


def response_times(data, commands, blocks, closed):
    """Match markers only inside their request window. Never issue a command."""
    expected = {"ping": (PONG,), "status": (STATUS, USB), "network": (ECM,), "ufs": (QUEUE,),
                "display": (DISPLAY,), "gpio": (TLMM,), "gpu": (GPU_BEGIN, GPU_END)}
    builds = re.findall(rb"\bt733-build=76b-wpss([0-9]{2})(?=[\s\0])", data)
    numbered = int(builds[0]) >= 50 if builds else b"NativeUfs: snapshot=" in data
    if numbered:
        sys.path.insert(0, str(ROOT / "rebuild76/wifi"))
        import ufs_report
        expected["ufs"] = (re.compile(rb"NativeUfs: (snapshot queue-lock-busy|snapshot=[1-9]\d{0,19} "
                                      rb"part=4/4 [^\r\n\0]{1,209})(?=[\r\n\0])"),)
    results = []
    for index, cmd in enumerate(commands):
        if cmd.name not in expected:
            continue
        last = index + 1 == len(commands)
        stop = len(data) if last else commands[index + 1].offset
        record = dict(command=cmd.name, offset=cmd.offset)
        results.append(record)
        # The two serial counters are printed together. The network, UFS,
        # GPIO and DVFS parts of status run later, outside the USB lock.
        markers = [list(pattern.finditer(data, cmd.offset, stop)) for pattern in expected[cmd.name]]
        if any(len(matches) > 1 for matches in markers):
            record["marker"] = "ambiguous"
            continue
        if not all(markers):
            record["marker"] = "pending" if last and not closed else "missing"
            continue
        reply = markers[-1][0]
        if len(markers) > 1:
            if markers[0][0].end() > reply.start():
                record["marker"] = "out_of_order"
                continue
        if cmd.name == "status":
            record["recoveries"], record["failures"] = map(int, reply.groups())
        busy = ((cmd.name == "ufs" and reply[1] == b"snapshot queue-lock-busy") or
                (cmd.name == "display" and reply[1].startswith(b"unavailable")))
        if numbered and cmd.name == "ufs":
            window = data[cmd.offset:stop]
            if busy and any(m in window for m in (*ufs_report.LEGACY, ufs_report.PREFIX)):
                raise ValueError("mixed busy and complete UFS reports")
            if not busy:
                row = ufs_report.decode(window, 50)
                record.update(sequence=row["sequence"], healthy=row["healthy"])
        record["marker"] = "busy" if busy else "received"
        # Include the line terminator even when it arrived in a separate read.
        block = bisect_left(blocks, reply.end() + 1, key=lambda entry: entry[0])
        when = datetime.datetime.fromisoformat(blocks[block][1])
        elapsed = (when - cmd.time).total_seconds() if when.utcoffset() is not None else -1
        record["host_ms"] = round(elapsed * 1000, 3) if elapsed >= 0 else None
    return results


def serial_reports(data, commands, closed):
    """Accept only complete counter groups in one status command window."""
    builds = re.findall(rb"\bt733-build=76b-wpss([0-9]{2})(?=[\s\0])", data)
    if len(builds) > 1:
        raise ValueError("multiple boots in serial capture")
    # WPSS49 and earlier only have submission counters. A missing CDC
    # line on a new build must never downgrade it to the earlier format.
    with_cdc = int(builds[0]) >= 50 if builds else b"T733 CDC:" in data
    expected = (STATUS, USB, CDC) if with_cdc else (STATUS, USB)
    if SERIAL_MARK.search(data, 0, commands[0].offset if commands else len(data)):
        raise ValueError("serial counters before first command")
    written = 0
    reports = []
    for i, cmd in enumerate(commands):
        # The first explicit ping in passive mode starts with a blank line.
        written += len(cmd.name.encode("ascii")) + 1 + int(i == 0 and cmd.name == "ping")
        last = i + 1 == len(commands)
        end = len(data) if last else commands[i+1].offset
        markers = list(SERIAL_MARK.finditer(data, cmd.offset, end))
        if cmd.name != "status":
            if markers:
                raise ValueError(f"serial counters outside status at {cmd.offset}")
            continue
        if len(markers) > len(expected):
            raise ValueError(f"extra serial counters at {cmd.offset}")
        matches = []
        for marker, pattern in zip(markers, expected):
            part = pattern.match(data, marker.start(), end)
            if not part:
                if last and not closed and not re.search(rb"[\r\n\0]", data[marker.start():end]):
                    break
                raise ValueError(f"invalid or reordered serial counters at {marker.start()}")
            matches.append(part)
        if len(matches) != len(expected):
            if last and not closed:
                return reports, cmd.offset
            raise ValueError(f"incomplete serial counters at {cmd.offset}")
        match = matches[0]
        tx, rx, logged, dropped, overwritten, resets = map(int, match.groups())
        record = dict(offset=match.start(), tx_minus_offset=tx-match.start(),
                      log_minus_offset=logged-match.start(), rx_minus_sent=rx-written,
                      dropped=dropped, overwritten=overwritten, resets=resets)
        if with_cdc:
            done, pending, residual, uncertain, skipped, cursor, replays = map(int, matches[2].groups())
            if replays:
                raise ValueError("device replay prevents serial comparison")
            if (tx != done + pending + residual + uncertain or cursor != done + skipped or
                    pending >= 2048 or cursor + pending > logged):
                raise ValueError(f"inconsistent CDC byte counters at {match.start()}")
            record["cdc"] = dict(submitted=tx, done=done, pending=pending, residual=residual,
                                 uncertain=uncertain, skipped=skipped, cursor=cursor,
                                 cursor_minus_offset=cursor-match.start(), replays=replays)
        reports.append(record)
    return reports, None


def passive_report(name):
    """Account for a single passive collector session, without printing console text."""
    blocks = []
    data, commands, ended, delay = passive_session(name, blocks=blocks)
    reports, pending = serial_reports(data, commands, ended)
    return dict(capture=name, received=len(data), closed=ended,
                retained=compare_retained(data) if ended else None,
                first_receive_ms=delay,
                starts_at_kernel_banner=data.startswith(b"Darwin Kernel Version "),
                ping=sum(c.name == "ping" for c in commands),
                pong=data.count(b"T733 DEBUG: pong T733DBG001"),
                help_lines=data.count(b"T733 DEBUG: commands help"),
                status_requests=sum(c.name == "status" for c in commands), reports=reports,
                pending_status_offset=pending,
                responses=response_times(data, commands, blocks, ended))


def ufs_history(name):
    """Compare completed queue snapshots without reading any request contents."""
    sys.path.insert(0, str(ROOT / "rebuild76/wifi"))
    import ufs_report
    from radio_versions import CURRENT
    data, commands, closed, _ = passive_session(name)
    builds = re.findall(rb"\bt733-build=76b-wpss([0-9]{2})(?=[\s\0])", data)
    if (len(builds) != 1 or data.count(b"t733-build=") != 1 or not 30 <= int(builds[0]) <= CURRENT
            or b"Darwin Kernel Version " in data[1:]):
        raise ValueError("expected one WPSS boot")
    prefix = data[:commands[0].offset] if commands else data
    if b"t733-build=" not in prefix or any(
            marker in prefix for marker in (ufs_report.PREFIX, ufs_report.BUSY, *ufs_report.LEGACY)):
        raise ValueError("UFS counters or build outside command windows")
    version = int(builds[0])
    return dict(capture=name, received=len(data), closed=closed, version=version,
                **ufs_report.history(data, commands, closed, version))


def network_history(name):
    """Group validated Wi-Fi responses by observed carrier generation, entirely offline."""
    sys.path.insert(0, str(ROOT / "rebuild76/wifi"))
    from radio_versions import CURRENT
    from wifi_status import parse

    data, commands, closed, _ = passive_session(name)
    builds = re.findall(rb"\bt733-build=([^\s\0]+)", data)
    if (len(builds) != 1 or data.count(b"t733-build=") != 1
            or not re.fullmatch(rb"76b-wpss[0-9]{2}", builds[0])
            or b"Darwin Kernel Version " in data[1:]):
        raise ValueError("expected one tagged WPSS boot")
    version = int(builds[0][-2:])
    if not 39 <= version <= CURRENT:
        raise ValueError(f"expected a WPSS39 through WPSS{CURRENT} capture")
    groups = []
    pending = None
    previous_failed = None
    samples = 0
    markers = (b"T733 WIFI ", b"T733 ECM: alt=")
    prefix = data[:commands[0].offset] if commands else data
    if b"t733-build=" + builds[0] not in prefix or any(m in prefix for m in markers):
        raise ValueError("build or response outside command boundaries")
    for index, cmd in enumerate(commands):
        last = index + 1 == len(commands)
        end = len(data) if last else commands[index + 1].offset
        chunk = data[cmd.offset:end]
        if cmd.name not in ("status", "network"):
            if any(m in chunk for m in markers):
                raise ValueError("network counters without a matching command")
            continue
        point = dict(time=cmd.time.isoformat(), offset=cmd.offset, command=cmd.name)
        stats = parse(chunk, version=version, allow_unused=cmd.name == "status")
        if stats is None:
            if last and not closed:
                pending = point
                break
            raise ValueError(f"missing response at offset {cmd.offset}")
        if len(STATUS.findall(chunk)) != int(cmd.name == "status"):
            raise ValueError(f"unexpected status count at offset {cmd.offset}")
        # The address breakdown resets on confirmation and survives loss of
        # carrier. Link totals and configd failures span the entire boot.
        association = stats.get("address", {}).get("association")
        if not groups or groups[-1]["association"] != association:
            groups.append(dict(association=association, samples=[]))
        failed = stats.get("registry", {}).get("failed")
        point["new_configd_failures"] = (failed - previous_failed
                                         if failed is not None and previous_failed is not None and failed >= previous_failed
                                         else None)
        previous_failed = failed
        groups[-1]["samples"].append(dict(point, counters=stats))
        samples += 1
    return dict(capture=name, build=builds[0].decode(), closed=closed, received=len(data),
                samples=samples, pending=pending, groups=groups)


def frame_summary(chunk):
    """Join the nine parts of each DPU observation before interpreting its result."""
    headers = re.findall(rb"T733 frame-profile-summary: clock=continuous units=us capacity=(\d+) "
                         rb"count=(\d+) overwritten=(\d+) latest_sequence=(\d+)(?=[\r\n\0])", chunk)
    if len(headers) != 1:
        raise ValueError("missing or repeated frame history header")
    capacity, count, overwritten, latest = map(int, headers[0])
    if not 0 <= count <= capacity <= 512 or latest != count + overwritten:
        raise ValueError("inconsistent frame ring counters")
    rows = {}
    for m in re.finditer(rb"T733 frame-profile: sequence=(\d+) part=(\d+) ([^\r\n\0]{1,212})(?=[\r\n\0])", chunk):
        sequence, part = map(int, m.groups()[:2])
        row = rows.setdefault(sequence, {})
        if part in row or part > 8:
            raise ValueError("repeated or out-of-range frame part")
        row[part] = m[3]
    if (sorted(rows) != list(range(latest-count+1, latest+1)) or
            chunk.count(b"T733 frame-profile: ") != 9 * count):
        raise ValueError("incomplete frame history")
    records = []
    for sequence in sorted(rows):
        row = rows[sequence]
        if sorted(row) != list(range(9)):
            raise ValueError("incomplete frame")
        fields = dict(pair.split(b"=", 1) for part in range(9) for pair in row[part].split())
        if fields[b"parts"] != b"9":
            raise ValueError("unknown frame history format")
        record = {k: int(fields[k.encode()]) for k in ("frame_id", "completion", "queued", "accepted_us")}
        record.update(sequence=sequence, status=int(fields[b"status"], 16))
        records.append(record)
    successful = [v for v in records if v["queued"] == 1 and v["status"] == 0]
    return dict(count=count, overwritten=overwritten, parts=count*9,
                surfaces=sum(v["completion"] == 1 for v in successful),
                blanks=sum(v["completion"] == 2 for v in successful),
                failures=sum(v["status"] != 0 for v in records),
                last=records[-1] if records else None)


def blank_history(data, closed):
    """Separate a delayed gate from full sleep. OUT shows only the GPIO latch."""
    reports = []
    for m in re.finditer(rb"T733 display: blank=", data):
        row = BLANK.match(data, m.start())
        if not row:
            if not closed and not re.search(rb"[\r\n\0]", data[m.start():]):
                return dict(workers=reports, pending=True)
            raise ValueError(f"incomplete blank worker at {m.start()}")
        (blank, epoch, awake, level, boost, gated, error, applied, latch, deferred,
         attempts, stale) = map(int, row.groups())
        if (epoch > 0xffffffff or epoch % 2 != blank or level > 255 or
                (applied > 255 and applied != 0xffffffff) or deferred > 0xffffffff or
                (blank and (attempts or stale)) or (stale and not error)):
            raise ValueError(f"invalid blank worker at {m.start()}")
        # A content callback can also replace a pending timer without
        # toggling power. Count only actual successful restore attempts.
        held = bool(blank and awake and level and gated and not (boost or latch or error))
        restored = bool(not blank and awake and level and attempts and not (error or gated or stale)
                        and boost and latch and applied == level)
        reports.append(dict(offset=m.start(), epoch=epoch, blank=bool(blank), awake=bool(awake),
                            level=level, applied=applied, latch_matches=boost == latch,
                            gated=bool(gated), deferred=deferred, attempts=attempts,
                            stale=bool(stale), result=error, gate_latched=held, restore_latched=restored))
    return dict(workers=reports, pending=False)


def display_history(name):
    """Read frame completions, power transitions and pen counters without input coordinates."""
    blocks = []
    data, commands, closed, _ = passive_session(name, blocks=blocks)
    responses = response_times(data, commands, blocks, closed)
    frames = []
    transport = []
    expects_bus = bool(re.search(rb"\bt733-build=76b-wpss[5-9][0-9](?=[\s\0])", data))
    extra = {}
    if expects_bus or BLANK.search(data) or GATE.search(data):
        extra["blank_control"] = blank_history(data, closed)
    for i, cmd in enumerate(commands):
        if cmd.name == "display":
            stop = commands[i+1].offset if i+1 < len(commands) else len(data)
            rows = list(DISPLAY_BUS.finditer(data, cmd.offset, stop))
            prefixes = data.count(b"NativeGeniI2c: engine=a88000", cmd.offset, stop)
            heads = list(DISPLAY.finditer(data, cmd.offset, stop))
            if not rows:
                ready = len(heads) == 1 and heads[0][1].startswith(b"ready=")
                if prefixes or (expects_bus and ready):
                    if not closed and i+1 == len(commands) and prefixes <= 1:
                        transport.append(dict(time=cmd.time.isoformat(), pending=True))
                        continue
                    raise ValueError(f"incomplete SE10 snapshot at {cmd.offset}")
                continue
            if (len(rows) != 1 or prefixes != 1 or len(heads) != 1 or heads[0].end() > rows[0].start()
                    or heads[0][1].startswith(b"unavailable")):
                raise ValueError(f"ambiguous SE10 snapshot at {cmd.offset}")
            row = rows[0]
            sample = dict(time=cmd.time.isoformat(), offset=row.start(), busy=row[1] is None)
            if "blank_control" in extra:
                gates = list(GATE.finditer(data, cmd.offset, stop))
                if (len(gates) != 1 or data.count(b"T733 display: blank epoch=", cmd.offset, stop) != 1
                        or not heads[0].end() <= gates[0].start() < row.start()):
                    raise ValueError(f"ambiguous backlight snapshot at {cmd.offset}")
                epoch, gated, requested, latch, deferred = map(int, gates[0].groups())
                if max(epoch, deferred) > 0xffffffff:
                    raise ValueError(f"invalid backlight counters at {cmd.offset}")
                sample.update(epoch=epoch, gated=bool(gated), requested=bool(requested),
                              latch=latch, latch_matches=latch == int(heads[0][1].split(b"boost=")[1]),
                              deferred=deferred)
            if not sample["busy"]:
                gpio, hz, phases, errors = map(int, row.groups()[:4])
                if hz != 100000 or errors > phases:
                    raise ValueError(f"invalid SE10 counters at {cmd.offset}")
                sample.update(gpio=bool(gpio), hz=hz, transactions=phases, errors=errors,
                              irq=int(row[5], 16), status=int(row[6], 16), offline=bool(int(row[7])))
            transport.append(sample)
            continue
        if cmd.name != "gpu":
            continue
        response, = [v for v in responses if v["offset"] == cmd.offset and v["command"] == "gpu"]
        point = dict(time=cmd.time.isoformat(), marker=response["marker"])
        if response["marker"] == "received":
            stop = commands[i+1].offset if i+1 < len(commands) else len(data)
            start = GPU_BEGIN.search(data, cmd.offset, stop).end()
            end = GPU_END.search(data, start, stop).start()
            point.update(frame_summary(data[start:end]))
        frames.append(point)
    transitions = []
    for m in re.finditer(rb"T733 (display|touch|pen): (panel awake|display awake|snapshot ready|"
                         rb"brightness|blank|blank epoch|state|reports|first report contact|restored lines)"
                         rb"=([^\r\n\0]{1,215})(?=[\r\n\0])", data):
        # Accept only numeric counters. Ignore touch coordinates and packet dumps.
        if not re.fullmatch(rb"-?[0-9]+(?:/[0-9]+)?(?: [a-z_]+=-?[0-9]+(?:/[0-9]+)?)*", m[3]):
            continue
        idx = bisect_left(blocks, m.end()+1, key=lambda block: block[0])
        transitions.append(dict(time=blocks[idx][1], offset=m.start(), source=m[1].decode(),
                                event=m[2].decode(), values=m[3].decode()))
    return dict(capture=name, received=len(data), closed=closed, frames=frames,
                transitions=transitions, display_i2c=transport, **extra)


def rule_source(name):
    expected = (ROOT / name).read_bytes()
    for base in ("/etc", "/run", "/usr/local/lib", "/usr/lib"):
        rule = Path(base) / "udev/rules.d" / name
        if rule.exists() or rule.is_symlink():
            return base if rule.read_bytes() == expected else "different"
    return "missing"


def observe(port):
    """Report only known product identities, device numbers and access bits."""
    try:
        dev = port.resolve(strict=True)
        number = (dev / "devnum").read_text().strip()
        vid, pid, product = ((dev / key).read_text().strip()
                             for key in ("idVendor", "idProduct", "product"))
        if (vid, pid, product) == ("18d1", "d001", "SAMSUNG_gts7fewifi"):
            stage = "recovery-USB"
        elif (vid, pid) == ("1209", "0001"):
            stage = {
                ("T733UEFI001", "T733 Boot Menu"): "UEFI",
                ("T733DBG001", "T733 Kernel Log and Ethernet"): "XNU",
            }.get(((dev / "serial").read_text().strip(), product), "unknown")
        else:
            stage = "unknown"
        allowed = (dev / "authorized").read_text().strip()
        interfaces = sorted(p.read_text().strip() for p in dev.glob("*:*/authorized"))
        ports = []
        if stage in ("UEFI", "XNU"):
            for tty in sorted(Path("/sys/class/tty").glob("ttyACM[0-9]*")):
                if dev in tty.resolve().parents:
                    ports.append((tty.name, os.access(Path("/dev") / tty.name, os.R_OK | os.W_OK)))
        if (dev / "devnum").read_text().strip() != number:
            return "changing", False
        ready = (stage in ("UEFI", "XNU") and allowed == "1" and bool(interfaces)
                 and all(value == "1" for value in interfaces) and len(ports) == 1 and ports[0][1])
        return (f"{stage} dev={number} authorized={allowed} interfaces={interfaces} tty_rw={ports}",
                ready)
    except OSError:
        return "absent or enumerating", False


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--usb-port", default="1-2")
    action = parser.add_mutually_exclusive_group()
    action.add_argument("--wait-xnu", type=int, default=0, metavar="SECONDS",
                        help="Observe transitions until the XNU tty is accessible")
    action.add_argument("--passive-capture", metavar="BASENAME",
                        help="Compare a passive collector file to its events and status counters offline")
    action.add_argument("--network-history", metavar="BASENAME",
                        help="Read anonymous Wi-Fi counters grouped by association from a local capture")
    action.add_argument("--display-history", metavar="BASENAME",
                        help="Read completed swaps, panel power and pen counters from a local capture")
    action.add_argument("--ufs-history", metavar="BASENAME",
                        help="Join UFS counter groups within status and ufs command boundaries")
    args = parser.parse_args()
    if args.passive_capture or args.network_history or args.display_history or args.ufs_history:
        try:
            if args.ufs_history:
                report = ufs_history(args.ufs_history)
            elif args.display_history:
                report = display_history(args.display_history)
            elif args.network_history:
                report = network_history(args.network_history)
            else:
                report = passive_report(args.passive_capture)
            print(json.dumps(report, indent=2))
        except (ValueError, OSError, KeyError, TypeError) as error:
            parser.error(str(error))
        return 0
    if not re.fullmatch(r"[0-9]+-[0-9]+(?:\.[0-9]+)*", args.usb_port) or not 0 <= args.wait_xnu <= 600:
        parser.error("expected USB topology such as 1-2 and a wait of 0..600 seconds")
    for name in ("71-t733-menu.rules", "71-t733-console.rules"):
        print(name, rule_source(name), flush=True)
    port = Path("/sys/bus/usb/devices") / args.usb_port
    deadline = time.monotonic() + args.wait_xnu
    last = None
    while True:
        status, ready = observe(port)
        if status != last:
            print(datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="milliseconds"),
                  args.usb_port, status, flush=True)
            last = status
        if not args.wait_xnu or (ready and status.startswith("XNU ")):
            return 0
        if time.monotonic() >= deadline:
            return 1
        time.sleep(0.1)


if __name__ == "__main__":
    raise SystemExit(main())

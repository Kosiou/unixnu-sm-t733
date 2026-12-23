"""Summarize SM5714 reports from local collector sessions. No device commands."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import runpy

ROOT = Path(__file__).resolve().parents[2]
PASSIVE = runpy.run_path(str(ROOT / "t733-usb-status.py"))["passive_session"]
SAMPLE = re.compile(
    rb"sample=(\d+) valid=([a-f0-9]{1,8}) result=(-?\d+) published=([01]) "
    rb"soc_permille=(-?\d+) voltage_mv=(-?\d+) current_ma=(-?\d+) "
    rb"external=([01]) charging=([01]) full=([01]) present=([01]) retained_percent=(\d+)")
QUALITY = re.compile(rb"quality sample=(\d+) incomplete=(\d+) missing-power=(\d+)")
IRQ = re.compile(
    rb"IRQ count=(\d+) source=([a-f0-9]+) remaining=([a-f0-9]+) "
    rb"charger=[a-f0-9]{2}(?:/[a-f0-9]{2}){4} muic=[a-f0-9]{2}/[a-f0-9]{2} "
    rb"fg=[a-f0-9]{4} drain=(-?\d+) armed=([01]) retries=(\d+)")


def span(values):
    return [min(values), max(values)] if values else None


def charger_history(data, version, deliveries):
    prefix = b"T733 charge: "
    rows = list(re.finditer(prefix + rb"seq=(\d+) rc=(-?\d+) (?:disabled=([01])|"
                            rb"mode=(\d+) q4=([01]) aicl=([01]) wdt=([01]) "
                            rb"input_ma=(\d+) fast_ma=(\d+) float_mv=(\d+) topoff_ma=(\d+))(?=[\r\n\0])", data))
    if len(rows) != data.count(prefix) or (version < 57 and rows):
        raise ValueError("unexpected or truncated charge report")
    fast_codes = {n * 15625 // 1000 for n in range(7, 225)}
    voltages = {3700, 3750, 3800, 3850, 3900, 4000} | set(range(4050, 4621, 10))
    settings, last, changed, disabled = Counter(), 0, 0, None
    for row in rows:
        seq, rc = int(row[1]), int(row[2])
        if (disabled is not None or not last < seq <= len(deliveries) or
                deliveries[seq-1][4] != b"1" or row.start() <= deliveries[seq-1].end() or
                (seq < len(deliveries) and row.end() >= deliveries[seq].start())):
            raise ValueError("unmatched charge and cell reports")
        last = seq
        if rc:
            if row[3] == b"1":
                disabled = rc
            elif rc == -11 and row[3] == b"0":
                changed += 1
            else:
                raise ValueError("inconsistent charge read failure")
            continue
        if row[3] is not None:
            raise ValueError("missing charger settings")
        values = tuple(map(int, row.groups()[3:]))
        mode, q4, aicl, wdt, limit, fast, voltage, topoff = values
        if (mode > 15 or limit not in range(100, 3276, 25) or fast not in fast_codes
                or voltage not in voltages or topoff not in range(100, 801, 25)):
            raise ValueError("invalid SM5714 settings")
        settings[values] += 1
    keys = ("mode", "q4", "aicl", "wdt", "input_ma", "fast_ma", "float_mv", "topoff_ma")
    return dict(reports=len(rows), changed=changed, disabled_rc=disabled,
                programmed=[dict(zip(keys, values), reports=count) for values, count in settings.items()])


def power_history(data, version, batches, deliveries, closed):
    prefix = b"T733 power: "
    rows = list(re.finditer(prefix + rb"seq=(\d+) published=([01]) centic=(-?\d+) "
                            rb"reads=(\d+)/(\d+) tables=(\d+)/(\d+)(?=[\r\n\0])", data))
    if (len(rows) != data.count(prefix) or (version < 59 and rows)
            or (version >= 59 and not 0 <= len(deliveries) - len(rows) <= int(not closed))):
        raise ValueError("incomplete power source reports")
    if not rows:
        return None
    last, readings = (0, 0, 0, 0), []
    for i, row in enumerate(rows):
        seq, published, centic, *counts = map(int, row.groups())
        if (seq != i + 1 or row.start() <= deliveries[i].end() or
                (i + 1 < len(batches) and row.end() >= batches[i+1].start()) or
                (published and (deliveries[i][4] != b"1" or centic != int(batches[i][9]) * 10)) or
                (not published and centic) or
                any(not old <= new < 1 << 32 for old, new in zip(last, counts))):
            raise ValueError("inconsistent system temperature delivery")
        last = counts
        if published:
            readings.append(centic)
    return dict(reports=len(rows), published=len(readings), centi_c=span(readings),
                powerd=dict(reads=last[0], tables=last[2]),
                thermalmonitord=dict(reads=last[1], tables=last[3]))


def cell_history(data, version, closed):
    thermal, battery = b"T733 thermal: cell ", b"T733 battery: cell "
    end = rb"(?=[\r\n\0])"
    batches = list(re.finditer(thermal + rb"seq=(\d+) rc=(-?\d+) step=([0-9]) shots=(\d+) "
                               rb"edges=(\d+) restore=(-?\d+) quality=([0-3]) uv=(\d+) decic=(-?\d+)" + end, data))
    deliveries = list(re.finditer(battery + rb"seq=(\d+) gauge=(\d+) valid=([01]) confirmed=([01])" + end, data))
    if (len(batches) != data.count(thermal) or len(deliveries) != data.count(battery)
            or not 0 <= len(batches) - len(deliveries) <= 1):
        raise ValueError("incomplete or duplicate cell readout")
    charger = charger_history(data, version, deliveries)
    system = power_history(data, version, batches, deliveries, closed)
    if not batches:
        return dict(batches=0, confirmed=0, charger=charger)
    initial = data.find(b"T733 adc7: input=14b samples=5 quality=0 ")
    if (version < 55 or data.count(b"t733-adc-info=4") != 1 or initial < 0 or
            initial > batches[0].start() or data.count(b"T733 thermal: gpio2 checked=1 attempted=1 isolated=1 rc=0 restore=0") != 1):
        raise ValueError("unverified ADC7 handoff")
    readings, gauges = [], []
    failed = False
    confirmed = 0
    for i, row in enumerate(batches):
        seq, rc, step, shots, edges, restore, quality, uv, decic = map(int, row.groups())
        valid = not (rc or restore or quality)
        if (seq != i + 1 or failed or shots > 5 or
                (not rc and (step != 9 or edges != 5 or shots != 5))
                or (valid and not (75073 <= uv <= 978602 and -200 <= decic <= 900))
                or (not valid and (uv or decic or not quality))):
            raise ValueError("inconsistent cell acquisition")
        failed = not valid
        if i >= len(deliveries):
            break
        delivered, gauge, ok, match = map(int, deliveries[i].groups())
        if (delivered != seq or gauge <= (gauges[-1] if gauges else 0) or ok != valid
                or match > ok or deliveries[i].start() <= row.end() or
                (i+1 < len(batches) and deliveries[i].end() >= batches[i+1].start())):
            raise ValueError("inconsistent cell property readback")
        gauges.append(gauge)
        if match:
            readings.append(decic)
            confirmed += 1
    return dict(batches=len(batches), deliveries=len(deliveries), confirmed=confirmed, charger=charger, system=system,
                gauge_range=span(gauges), confirmed_deci_c=span(readings), stopped=failed,
                pending=not closed and len(batches) != len(deliveries),
                missing_delivery=closed and len(batches) != len(deliveries))


def summarize(name):
    session = PASSIVE(name)
    data = session.data
    tags = re.findall(rb"\bt733-build=76b-wpss(\d{2})(?=[\s\0])", data)
    if data.count(b"t733-build=") != 1 or len(tags) != 1 or b"Darwin Kernel Version " in data[1:]:
        raise ValueError("expected a single tagged WPSS boot")
    version = int(tags[0])
    # An active capture can end between the quality line and its sample.
    if not session.closed and data and data[-1] not in (0, 10, 13):
        data = data[:1+max(data.rfind(c) for c in (b"\n", b"\r", b"\0"))]
    lines = re.findall(rb"T733 battery: ([^\r\n\0]{1,225})(?=[\r\n\0])", data)
    if len(lines) != data.count(b"T733 battery: "):
        raise ValueError("truncated battery record")
    states = Counter()
    samples, soc, volts, amps = [], [], [], []
    partial = irq_rows = irq_busy = irq_error = 0
    previous = (0, 0, 0)
    pending = quality = None
    published = False
    for line in lines:
        if line.startswith(b"quality "):
            m = QUALITY.fullmatch(line)
            if not m or pending or version < 50:
                raise ValueError("unexpected battery quality record")
            pending = tuple(map(int, m.groups()))
            continue
        if line.startswith(b"IRQ "):
            m = IRQ.fullmatch(line)
            if not m or pending:
                raise ValueError("malformed IRQ record or missing sample")
            drain, armed, retries = map(int, m.groups()[3:])
            if (armed and (drain or int(m[3], 16))) or bool(retries) == bool(armed):
                raise ValueError("inconsistent GPIO54 rearm")
            irq_rows += 1
            irq_busy += not armed
            irq_error += bool(drain)
            continue
        if not line.startswith(b"sample="):
            if pending:
                raise ValueError("missing battery sample")
            continue
        m = SAMPLE.fullmatch(line)
        if not m:
            raise ValueError("malformed battery sample")
        index, valid = int(m[1]), int(m[2], 16)
        rc, live, charge, mv, ma, external, charging, full, present, retained = map(int, m.groups()[2:])
        current = (valid & 0x11) == 0x11
        incomplete = bool(rc) or valid != 0x3f
        if (valid & ~0x3f or not 0 < index < 1 << 32 or (samples and index <= samples[-1])
                or (published and not live) or (live and not published and not current and version >= 50
                                               and (samples or index == 1))
                or (charging and full) or retained > 100 or (not valid & 1 and charge != -1)
                or (not valid & 2 and mv != -1) or (not valid & 4 and ma)
                or (not valid & 16 and (external or charging or full or present))):
            raise ValueError("inconsistent battery fields")
        if version >= 50:
            if not pending or pending[0] != index:
                raise ValueError("missing or unmatched quality count")
            count, bad, missing = (a-b for a, b in zip(pending, previous))
            if not (0 <= missing <= bad <= count and
                    missing >= int(not current) and bad >= int(incomplete) and
                    bad - missing >= int(incomplete and current) and count - bad >= int(not incomplete)):
                raise ValueError("inconsistent quality counters")
            previous = pending
            quality = dict(through=index, incomplete=pending[1], missing_power=pending[2])
            pending = None
        samples.append(index)
        published = bool(live)
        partial += incomplete
        if valid & 1:
            if not 0 <= charge <= 1000:
                raise ValueError("invalid SOC")
            soc.append(charge)
        if valid & 2:
            volts.append(mv)
        if valid & 4:
            amps.append(ma)
        if valid & 16:
            states[external, charging, full, present] += 1
    if pending and session.closed:
        raise ValueError("incomplete battery report at disconnect")
    hosts = re.findall(rb"T733 fuel: GPIO host hz=(\d+) timeout-us=(\d+) start=(-?\d+) restore=(-?\d+)(?=[\r\n\0])", data)
    if len(hosts) != data.count(b"T733 fuel: GPIO host ") or (version < 50 and hosts):
        raise ValueError("invalid GPIO host summary")
    return dict(capture=name, version=version, closed=session.closed, received=len(session.data),
                cell=cell_history(data, version, session.closed),
                host=[dict(zip(("hz", "clock_timeout_us", "start", "restore"), map(int, row))) for row in hosts],
                registrations=data.count(b"T733 battery: IOPMPowerSource registered "),
                reports=len(samples), reported_indices=span(samples), incomplete_reports=partial,
                sample_counters=quality, pending_quality=pending[0] if pending else None,
                soc_permille=span(soc), voltage_mv=span(volts), nonpositive_voltage=sum(v <= 0 for v in volts),
                current_ma=span(amps), irq_reports=irq_rows, drain_errors=irq_error, unarmed=irq_busy,
                power=[dict(external=e, charging=c, full=f, present=p, reports=n)
                       for (e, c, f, p), n in sorted(states.items())])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("captures", nargs="+", help="basenames in logs/t733-console")
    try:
        print(json.dumps([summarize(name) for name in parser.parse_args().captures], indent=2))
    except (ValueError, OSError, KeyError, TypeError) as exc:
        parser.error(str(exc))

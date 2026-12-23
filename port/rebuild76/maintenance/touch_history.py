"""Review only FT8203 frame counts and power transitions in existing USB captures."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import runpy

ROOT = Path(__file__).resolve().parents[2]
PASSIVE = runpy.run_path(str(ROOT / "t733-usb-status.py"))["passive_session"]
PREFIX = b"T733 touch: "
RULES = {
    "start": rb"FT8203 scanning 1600x2560 SPI=4800000 PIO IRQ81 worker",
    "power": rb"display awake=([01]) result=(-?\d+)",
    "release": rb"HID release reason=([0-5]) request=(\d+) before=(\d+) after=(\d+) attempts=([1-3]) observed=([01]) result=([0-9a-f]+)",
    "report": rb"HID report=(\d+) active=([0-9a-f]+) contacts=(\d+) slots=10 result=([0-9a-f]+) dispatch=\d+ digitizers=\d+",
    "failure": rb"frame result=(-?\d+) count=(\d+) wire-status=[0-9a-f]+ irq=([01])(?: head=(?:[0-9a-f]{2} ){15}[0-9a-f]{2})?",
    "frame": rb"frame=\d+ contacts=([0-9a-f]+) down=([0-9a-f]+) up=[0-9a-f]+(?: x0=\d+ y0=\d+)? delivered=\d+ irq=[01](?: head=[0-9a-f]{16}| held=([01]))",
    "queued": rb"queued frame after empty result=(-?\d+) active=([01])",
}


def summarize(name):
    session = PASSIVE(name)
    data = session.data
    tags = re.findall(rb"\bt733-build=76b-wpss(\d{2})(?=[\s\0])", data)
    if len(tags) != 1 or data.count(b"t733-build=") != 1:
        raise ValueError("Expected a single WPSS build in this session")
    lines = re.findall(rb"(?m)^T733 touch: ([^\r\n\0]{1,226})(?=[\r\n\0])", data)
    events = Counter()
    maximum = last_report = last_active = last_sensor = gap = 0
    boundary = pending = None
    transitions = []
    for line in lines:
        for kind, pattern in RULES.items():
            m = re.fullmatch(pattern, line)
            if m:
                break
        else:
            continue
        events[kind] += 1
        if kind == "release":
            reason, request, before, after, attempts, observed = map(int, m.groups()[:6])
            ok = observed == 1 and before <= 10 and after == 0 and int(m[7], 16) == 0
            if not ok:
                events["release_failure"] += 1
            if reason == 5:
                events["shutdown_release_ok" if ok else "shutdown_release_failed"] += 1
            if reason in (1, 2):
                if pending is not None:
                    events["extra_release"] += 1
                pending = dict(reason=reason, request=request, before=before, after=after,
                               attempts=attempts, confirmed=ok)
        elif kind == "power":
            last_active = last_sensor = gap = 0
            awake, rc = map(int, m.groups())
            if pending and not rc and pending["reason"] != awake + 1:
                events["phase_mismatch"] += 1
            transitions.append(dict(awake=awake, result=rc, release=pending))
            pending = None
            boundary = "resume" if awake and not rc else None
        elif kind == "start":
            boundary = "start"
        elif kind == "failure":
            error, count, irq = map(int, m.groups())
            if error == -11:
                events["empty_irq_high" if irq else "empty_irq_low"] += 1
                if count == 1 and not last_active and last_sensor:
                    gap = last_sensor
            if error == -11 and count == 1 and boundary:
                events["empty_after_" + boundary] += 1
            elif error == -11:
                events["empty_during_scan"] += 1
            else:
                events["other_frame_failures"] += 1
            boundary = None
        elif kind == "queued":
            if int(m[1]):
                events["queued_failure"] += 1
            elif int(m[2]):
                events["queued_active"] += 1
            boundary = None
        elif kind == "frame":
            last_sensor = int(m[1], 16)
            if gap and gap == last_sensor == last_active and not int(m[2], 16):
                events["contacts_seen_again_without_down"] += 1
            if m[3] == b"1":
                events["held_frames"] += 1
            gap = 0
            boundary = None
        elif kind == "report":
            report, mask, contacts = int(m[1]), int(m[2], 16), int(m[3])
            if report <= last_report or mask >= 1024 or contacts != mask.bit_count():
                events["inconsistent_hid_count"] += 1
            if int(m[4], 16):
                events["report_failure"] += 1
            else:
                last_active = mask
            last_report = report
            maximum = max(maximum, contacts)
            boundary = None
    # Old HID reports do not state why a contact ended. Only an explicit
    # release record paired with a successful sleep can show this case.
    confirmed = sum(1 for step in transitions if not step["awake"] and not step["result"]
                    and (r := step["release"]) and r["reason"] == 1 and r["before"] >= 2 and r["confirmed"])
    prefixes = (b"FT8203 scanning ", b"display awake=", b"HID release reason=", b"queued frame after empty ",
                b"HID report=", b"frame result=", b"frame=")
    unmatched = sum(data.count(PREFIX + p) for p in prefixes) - sum(events[k] for k in RULES)
    return dict(capture=name, version=int(tags[0]), closed=session.closed, received=len(data),
                events=events, unmatched_or_partial=unmatched, maximum_observed_contacts=maximum,
                hid_errors=data.count(PREFIX + b"HID report result="), pending_release=pending,
                multi_contact_sleep_confirmed=confirmed, transitions=transitions)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", nargs="+", help="basenames in logs/t733-console")
    print(json.dumps([summarize(name) for name in parser.parse_args().captures], indent=2))

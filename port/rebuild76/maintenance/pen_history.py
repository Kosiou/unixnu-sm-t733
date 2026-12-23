"""Read W9021 evidence from a passive capture or one recorded return. No port access."""
import argparse
from bisect import bisect_left
from datetime import datetime
import json
from pathlib import Path
import re
import runpy


ROOT = Path(__file__).resolve().parents[2]
OPS = ("voltage_mv", "enable", "mode", "select_3300", "power_on", "power_off", "restore_3000")
MASKS = (0x1fff, 1, 7)
VOTE = re.compile(rb"vote op=([0-6]) slot=(\d{1,2}) answer=([0-9a-f]{1,8}) "
                  rb"status=([0-9a-f]{1,8}) irq=([0-9a-f]{1,8}) polls=(\d{1,3}) valid=([01])")
RECORDS = {
    "handoff": rb"handoff vote=[0-9a-f]{1,8} branch=[0-9a-f]{1,8} busy=[0-9a-f]{1,8} result=-?\d+",
    "pads": rb"pads fwe=[0-9a-f]+/[0-9a-f]+ irq=[0-9a-f]+/[0-9a-f]+ sda=[0-9a-f]+/[0-9a-f]+ scl=[0-9a-f]+/[0-9a-f]+",
    "supply": rb"supply raw=[0-9a-f]{1,8}/[0-9a-f]{1,8}/[0-9a-f]{1,8} known=[01]",
    "unavailable": rb"rail unavailable fresh=[01]",
    "stop_timeout": rb"stop timeout state=[0-6]",
    "resource": rb"ldoc13 groups=(\d+) vrm=(\d+) matches=(\d+) addr=([a-f0-9]+) aliases=(\d+) errors=(\d+) stable=([01])",
    "active": rb"rail active=([01]) mv=(\d+) en=(\d+) mode=(\d+)",
    "release": rb"rail release sent=(\d+) completed=(\d+) clear=(\d+) changed=([01]) enabled=([01]) blocked=([01]) safe=([01])",
    "timeout": rb"supply timeout op=(\d+) slot=(\d+)",
    "restored": rb"restored lines=([0-3])",
    "handoff_failed": rb"handoff failed idle=[01] irq=[01] normal=[01]",
    "pin_release_failed": rb"pin release failed",
    "address": rb"address try=(\d+) low=(\d+)/(\d+) missed=(\d+)/(\d+) idle=([01])/([01]) result=(-?\d+)",
    "limits": rb"limits project=(\d+) firmware=([a-f0-9]+) x=(\d+) y=(\d+) pressure=(\d+) tilt=(\d+)/(\d+) distance=(\d+)",
    "hid_stage": rb"HID stage=([0-9]|1[01]) match=([0-9a-f]{1,2}) polls=(\d{1,3})",
    "hid_final": (rb"HID final reports=(\d{1,10}) hover=(\d{1,10}) contact=(\d{1,10}) releases=(\d{1,10}) "
                  rb"pending=([01]) hid=(\d{1,10}) retry=(\d{1,10}) last=([0-9a-f]{1,8}) cause=([0-5]) result=(-?\d{1,10})"),
    "bound": rb"IOHIDEventDriver ready irq=39 transform=([0-7])",
    "first_report": rb"first report contact=([01])",
    "state": rb"state=(\d+) error=(-?\d+) awake=([01]) irq=(\d+) frames=(\d+) discarded=(\d+) other=(\d+) invalid=(\d+) bus=(\d+) hid=(\d+) pauses=(\d+)",
    "reports": rb"reports=(\d+) hover=(\d+) contact=(\d+) pressure=(\d+) tilt=(\d+) barrel=(\d+) inverted=(\d+) releases=(\d+) timeouts=(\d+)",
}
HID_STAGES = ("ready", "abi", "personality", "preload", "postload", "resource", "allocation",
              "init", "attach", "start", "binding_timeout", "stopping")
HID_MATCHES = ("descriptor", "bytes", "usage", "product", "driver", "driver_usage", "one_pen", "single_dispatch")
HID_EXITS = ("none", "range", "display", "timeout", "error", "stop")

# (operation, TCS1 slot, expected decoded value). Write replies do not
# contain a verified voltage or enable value. Only their following reads do.
INITIAL = ((0, 9, 3000), (1, 10, 0), (2, 11, 7))
SELECT = ((3, 12, None), (0, 11, 3300))
ENABLE = ((4, 13, None), (1, 9, 1))
DISABLE = ((5, 14, None), (1, 11, 0))
RESTORE = ((6, 15, None), (0, 10, 3000))


def rail_evidence(boot, stop=None):
    """Describe completed transactions. This cannot authorize a device operation."""
    parts = [boot] + ([stop] if stop is not None else [])
    events = [e for part in parts for e in part["events"]]
    kinds = [e["kind"] for e in events]
    votes = [e for e in events if e["kind"] == "vote"]
    trace = tuple((OPS.index(e["op"]), e["slot"], e.get("field")) for e in votes)
    positions = [i for i, kind in enumerate(kinds) if kind == "vote"]
    problems = []
    if any(part["unmatched_or_partial"] for part in parts):
        problems.append("incomplete_records")
    for kind in ("handoff_failed", "pin_release_failed", "timeout", "stop_timeout", "unavailable"):
        if kind in kinds:
            problems.append(kind)
    previous = {}
    for index, e in enumerate(votes):
        slot = e["slot"]
        if not e["driver_valid"] or e["status"] != "10101" or e["irq"] & ~2 or e["polls"] >= 100:
            problems.append("invalid_vote_%d" % (index + 1))
        if slot in previous and (e["op"] not in OPS[:3] or e["raw"] == previous[slot]):
            problems.append("reused_reply_%d" % (index + 1))
        previous[slot] = e["raw"]

    def one(kind):
        return events[kinds.index(kind)] if kinds.count(kind) == 1 else {}

    def detail(kind):
        return one(kind).get("detail", "")

    # Compare the two legal acquisition/return sequences separately.
    # WPSS48 stopped after selecting 3300; enable was never written.
    full = INITIAL + SELECT + ENABLE
    path = {
        full: "enabled_no_release_observed",
        full + DISABLE + RESTORE: "enable_disable_restore",
        INITIAL + SELECT + RESTORE: "restore_before_enable",
    }.get(trace, "other_or_incomplete")
    if path == "other_or_incomplete":
        problems.append("unexpected_sequence")
    if (detail("resource") != "ldoc13 groups=4 vrm=66 matches=1 addr=41500 aliases=0 errors=0 stable=1"
            or not detail("handoff").endswith(" busy=0 result=0") or not one("pads")
            or detail("supply") != "supply raw=bb8/0/7 known=1" or len(positions) < 4
            or not (kinds.index("resource") < kinds.index("handoff") < kinds.index("pads") <
                    positions[0] < positions[2] < kinds.index("supply") < positions[3])):
        problems.append("initial_state_unconfirmed")
    powered = trace[:7] == full
    expected_active = ("rail active=1 mv=3300 en=1 mode=7" if powered else
                       "rail active=0 mv=2147486948 en=0 mode=7" if boot["version"] == 48 else
                       "rail active=0 mv=3300 en=0 mode=7")
    count = 7 if powered else 5
    if (detail("active") != expected_active or len(positions) < count
            or positions[count - 1] >= kinds.index("active")):
        problems.append("acquisition_unconfirmed")
    first_read_ms = None
    if "address" in kinds:
        first = events[kinds.index("address")]
        if not powered or not one("active") or kinds.index("address") < kinds.index("active"):
            problems.append("address_without_enable")
        elif "received_at" in first and "received_at" in one("active"):
            delay = datetime.fromisoformat(first["received_at"]) - datetime.fromisoformat(one("active")["received_at"])
            if delay.total_seconds() >= 0:
                first_read_ms = round(delay.total_seconds() * 1000, 3)
    if "bound" in kinds and (not one("bound") or not one("limits") or "address" not in kinds or
            not kinds.index("address") < kinds.index("limits") < kinds.index("bound")):
        problems.append("hid_order")
    release = one("release")
    release_source = None
    reported_safe = None
    totals_match = False
    if release:
        release_source = "passive" if kinds.index("release") < len(boot["events"]) else "return"
        values = re.fullmatch(RECORDS["release"], release["detail"].encode())
        sent, completed, clear, changed, enabled, blocked, safe = map(int, values.groups())
        totals_match = sent == completed == clear == len(votes)
        reported_safe = bool(safe)
        if not totals_match:
            problems.append("accounting_mismatch")
        if changed or enabled or blocked or not safe:
            problems.append("driver_release_unconfirmed")
        if (detail("restored") != "restored lines=3" or len(positions) <= count or not one("active")
                or not (kinds.index("active") < kinds.index("restored") < positions[count]
                        <= positions[-1] < kinds.index("release"))):
            problems.append("release_order")
    elif stop is not None or path != "enabled_no_release_observed" or "restored" in kinds:
        problems.append("missing_or_duplicate_release")
    return dict(sequence=path, vote_count=len(votes), enable_written=any(op == 4 for op, _, _ in trace),
                last_voltage_read_mv=next((n for op, _, n in reversed(trace) if op == 0), None),
                last_enable_read=next((n for op, _, n in reversed(trace) if op == 1), None),
                address_attempts=kinds.count("address"), host_to_first_address_ms=first_read_ms,
                limits_observed=bool(one("limits")), hid_observed=bool(one("bound")),
                release_source=release_source, accounting_matches=totals_match, reported_safe=reported_safe,
                release_confirmed=bool(release and not problems), problems=problems)


def hid_evidence(boot, stop=None):
    """Keep input delivery independent of GPIO and power handoff evidence."""
    parts = [boot] + ([stop] if stop is not None else [])
    events = [e for part in parts for e in part["events"]]
    kinds = [e["kind"] for e in events]
    problems = []
    result = {}

    def one(kind):
        if kinds.count(kind) > 1:
            problems.append("duplicate_" + kind)
        elif kind in kinds:
            detail = events[kinds.index(kind)]["detail"]
            return re.fullmatch(RECORDS[kind], detail.encode("ascii"))
        return None

    limits, stage, bound, final = map(one, ("limits", "hid_stage", "bound", "hid_final"))
    if not any((limits, stage, bound, final, problems)):
        return None
    if limits:
        x, y, pressure, tx, ty, distance = map(int, limits.groups()[2:])
        result["supported_limits"] = (int(limits[1]) == 2 and 0 < int(limits[2], 16) < 65535 and
                                      0 < x <= 65535 and 0 < y <= 65535 and y * 15 <= x * 10 <= y * 17 and
                                      (pressure, tx, ty, distance) == (4095, 63, 63, 255))
    if stage:
        code, mask, polls = int(stage[1]), int(stage[2], 16), int(stage[3])
        result.update(stage=HID_STAGES[code], polls=polls)
        if polls:
            result["unmatched"] = [name for i, name in enumerate(HID_MATCHES) if not mask & (1 << i)]
        if (polls > 200 or (code == 0 and (not polls or mask != 255)) or
                (1 <= code <= 9 and (polls or mask)) or (code == 10 and (polls != 200 or mask == 255)) or
                (bound and code != 0)):
            problems.append("inconsistent_binding")
    if (stage or bound) and not result.get("supported_limits"):
        problems.append("limits_unconfirmed")
    if bound:
        result["irq_ready"] = True
    if final:
        reports, hover, contact, releases, pending, errors, retries = map(int, final.groups()[:7])
        last, cause, rc = int(final[8], 16), int(final[9]), int(final[10])
        if not bound or not stage:
            problems.append("missing_binding")
        if (max(reports, hover, contact, releases, errors, retries) > 0xffffffff or
                reports != hover + contact + releases or releases + pending > hover + contact or
                bool(last) != bool(errors) or retries > min(errors, 2 * (releases + pending)) or
                bool(cause) != bool(releases + pending) or (pending and (errors < 3 or retries < 2 or not rc))):
            problems.append("inconsistent_totals")
        if pending:
            problems.append("unreleased_input")
        result["final"] = dict(reports=reports, hover=hover, contact=contact, releases=releases,
                               pending=bool(pending), errors=errors, retries=retries, last_error=hex(last),
                               last_release_cause=HID_EXITS[cause], worker_result=rc)
    elif stage and bound and ("restored" in kinds or stop is not None):
        problems.append("missing_final")
    positions = [kinds.index(kind) for kind in ("limits", "hid_stage", "bound", "hid_final", "restored")
                 if kind in kinds]
    if positions != sorted(positions):
        problems.append("input_order")
    if any(part["unmatched_or_partial"] for part in parts):
        problems.append("incomplete_records")
    result["problems"] = problems
    return result


def records(data, blocks=None):
    events = []
    prefix = b"T733 pen: "
    complete = 0
    for m in re.finditer(rb"(?m)^T733 pen: ([^\r\n\0]{1,229})(?=[\r\n\0])", data):
        complete += 1
        record = {"offset": m.start()}
        if blocks is not None:
            block = bisect_left(blocks, m.end() + 1, key=lambda b: b[0])
            record["received_at"] = blocks[block][1]
        line = m[1]
        vote = VOTE.fullmatch(line)
        if vote:
            op = int(vote[1])
            raw = int(vote[3], 16)
            record.update(kind="vote", op=OPS[op], slot=int(vote[2]), raw=hex(raw),
                          status=vote[4].decode(), irq=int(vote[5], 16), polls=int(vote[6]),
                          driver_valid=bool(int(vote[7])))
            if op < len(MASKS):
                record["field"] = raw & MASKS[op]
        else:
            for kind, pattern in RECORDS.items():
                if re.fullmatch(pattern, line):
                    record.update(kind=kind, detail=line.decode("ascii"))
                    break
            else:
                # Never emit arbitrary text, coordinates or payloads.
                record["kind"] = "unparsed"
        events.append(record)
    return dict(unmatched_or_partial=data.count(prefix) - complete +
                sum(e["kind"] == "unparsed" for e in events),
                radio_return_ready=[int(x) for x in re.findall(rb"(?m)^T733 WLAN return_ready=([01])(?=[\r\n\0])", data)],
                events=events)


def history(name):
    blocks = []
    session = runpy.run_path(str(ROOT / "t733-usb-status.py"))["passive_session"](name, blocks=blocks)
    data = session.data
    tags = re.findall(rb"\bt733-build=76b-wpss(\d{2})(?=[\s\0])", data)
    if (data.count(b"t733-build=") != 1 or len(tags) != 1 or int(tags[0]) < 48
            or data.count(b"t733-pen=") != 1 or not re.search(rb"\bt733-pen=2(?=[\s\0])", data)):
        raise ValueError("Expected one powered-pen candidate starting at WPSS48")
    result = dict(capture=name, version=int(tags[0]), closed=session.closed, received=len(data),
                  host_commands=len(session.commands), **records(data, blocks))
    result["rail"] = rail_evidence(result)
    if (hid := hid_evidence(result)) is not None:
        result["hid"] = hid
    return result


def returned(tag):
    # The passive collector releases the port before authentication. Resolve
    # the other file by its one-shot log. Never infer the release from mtime.
    if not re.fullmatch(r"wpss[0-9]{2}", tag) or int(tag[4:]) < 49:
        raise ValueError("Pen return logging starts at WPSS49")
    folder = ROOT / "artifacts/twrp-t733-usb-12-2" / tag
    log = folder / "return.log"
    deploy = folder / "deploy.log"
    if folder.is_symlink() or any(p.is_symlink() or not p.is_file() for p in (log, deploy, folder / "started")):
        raise ValueError("Missing local return or deployment record")
    if deploy.read_text().splitlines().count(tag.upper() + "_VERIFIED") != 1:
        raise ValueError("Missing recorded deployment")
    # WPSS64 stopped in the initial read-only process lookup. The
    # authenticated handoff has its own immutable log and one capture.
    other = folder / "return-orderly.log"
    if other.is_symlink():
        raise ValueError("Invalid secondary return log")
    if other.exists():
        if (tag != 'wpss64' or not other.is_file() or
                log.read_text().splitlines() != ['停止，不自动重试。未能从截断的进程页核对当前启动'] or
                other.read_text().count('内核已受理一次有序重启') != 1):
            raise ValueError("Conflicting return records")
        log = other
    names = re.findall(r"(?m)^关机记录 (return-[0-9]{16,21}\.raw)$", log.read_text())
    if len(names) != 1:
        raise ValueError("Missing or ambiguous return capture")
    path = ROOT / "logs" / names[0]
    if path.is_symlink() or not path.is_file():
        raise ValueError("Missing local return capture")
    # The one-shot deployment identifies the build. A second boot with
    # the same tag would make the association ambiguous, even if older.
    arg = re.compile(rb"\bt733-build=76b-" + tag.encode() + rb"(?=[\s\0])")
    candidates = [p for p in (ROOT / "logs/t733-console").glob("t733-*.raw")
                  if not p.is_symlink() and p.is_file() and arg.search(p.read_bytes())]
    if len(candidates) != 1:
        raise ValueError("Missing or ambiguous passive boot record")
    boot = history(candidates[0].name)
    if not boot["closed"] or boot["version"] != int(tag[4:]):
        raise ValueError("Expected one closed passive session for this build")
    passive = candidates[0].read_bytes()
    if len(passive) != boot["received"] or b"T733 RETURN " in passive:
        raise ValueError("Passive session has changed or already contains a return")
    data = path.read_bytes()
    result = dict(capture=path.name, version=boot["version"], source=log.name,
                  boot_capture=boot["capture"], **records(data))
    result["rail"] = rail_evidence(boot, result)
    if (hid := hid_evidence(boot, result)) is not None:
        result["hid"] = hid
    # Early W9021 exits may release the rail in the passive file, and
    # startup failure may place the WLAN verdict there as well. Do not
    # treat byte offsets in two different streams as directly comparable.
    def marker(prefix, pattern):
        matches = [(i, m.start()) for i, part in enumerate((passive, data))
                   for m in re.finditer(rb"(?m)^" + pattern + rb"(?=[\r\n\0])", part)]
        if len(matches) == 1 and passive.count(prefix) + data.count(prefix) == 1:
            return matches[0]
        return None
    release = marker(b"T733 pen: rail release ", rb"T733 pen: " + RECORDS["release"])
    ready = marker(b"T733 WLAN return_ready=", rb"T733 WLAN return_ready=1")
    accepted = marker(b"T733 RETURN accepted", rb"T733 RETURN accepted")
    result["release_before_ready_and_ack"] = bool(release and ready and accepted
                                                  and accepted[0] == 1 and release < ready < accepted)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", nargs="?", help="basename in logs/t733-console")
    parser.add_argument("--return-build", help="read the separate shutdown file recorded for wpssNN")
    args = parser.parse_args()
    if bool(args.capture) == bool(args.return_build):
        parser.error("provide exactly one capture basename or --return-build wpssNN")
    print(json.dumps(returned(args.return_build) if args.return_build else history(args.capture), indent=2))

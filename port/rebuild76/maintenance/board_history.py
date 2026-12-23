"""Inspect board telemetry from one or more local T733 captures, without port access."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import runpy


ROOT = Path(__file__).resolve().parents[2]
SESSION = runpy.run_path(str(ROOT / "t733-usb-status.py"))["passive_session"]
BLUETOOTH = runpy.run_path(str(ROOT / "rebuild76/bluetooth/bt_history.py"))["inspect"]
END = rb"(?=[\r\n\0])"


def option(data, key, expected=b"1"):
    args = re.findall(rb"\b" + re.escape(key) + rb"=([^\s\0]+)", data)
    if len(args) != data.count(key + b"=") or args not in ([], [expected]):
        raise ValueError("ambiguous board option")
    return bool(args)


def counters(data, prefix, pattern):
    """Each counted record must have a complete, known numeric format."""
    matches = list(re.finditer(re.escape(prefix) + pattern + END, data))
    if len(matches) != data.count(prefix):
        raise ValueError("unrecognized or truncated " + prefix.decode("ascii"))
    return matches


def i2c(data):
    config = counters(data, b"NativeGeniI2c: firmware=",
                      rb"([a-f0-9]+) interface=([a-f0-9]+) wrapper=([a-f0-9]+) fifo=(\d+)/(\d+) width=(\d+)")
    start = counters(data, b"T733 display: SE10 I2C start result=", rb"(-?\d+)")
    if len(config) > 1 or len(start) > 1 or (config and start and config[0].start() >= start[0].start()):
        raise ValueError("ambiguous SE10 setup")
    report = dict(start=int(start[0][1]) if start else None)
    if config:
        row = config[0]
        report.update(firmware=int(row[1], 16), interface=int(row[2], 16), wrapper=int(row[3], 16),
                      tx_depth=int(row[4]), rx_depth=int(row[5]), width=int(row[6]))
    boost = counters(data, b"T733 display: MAX77816 voltage=", rb"([a-f0-9]{2}) result=(-?\d+)")
    if boost and (report["start"] != 0 or boost[0].start() <= start[0].start()):
        raise ValueError("no matching SE10 start")
    report.update(max77816_readbacks=len(boost),
                  max77816_confirmed=sum(int(m[1], 16) == 0x78 and int(m[2]) == 0 for m in boost),
                  max77816_results=dict(Counter(int(m[2]) for m in boost)),
                  fifo_failures=data.count(b"NativeGeniI2c: address=18 "),
                  invalid_fifo_counts=data.count(b"NativeGeniI2c: invalid RX words="))
    # GPIO errors for the W9021 and MAX77816 are distinct. A missing error
    # report cannot establish that a device acknowledged its address.
    gpio = counters(data, b"NativeGeniI2c: GPIO address=56 ",
                    rb"write=0 read=(17|32) result=(-?\d+)")
    attempts = counters(data, b"T733 pen: address try=",
                        rb"(\d+) low=\d+/\d+ missed=(\d+)/(\d+) idle=(-?\d+)/(-?\d+) result=(-?\d+)")
    if [int(m[1]) for m in attempts] != list(range(1, len(attempts) + 1)) or len(attempts) > 3:
        raise ValueError("ambiguous W9021 address sequence")
    pen = dict(query_errors=dict(Counter(int(m[2]) for m in gpio if m[1] == b"32")),
               interrupt_errors=dict(Counter(int(m[2]) for m in gpio if m[1] == b"17")),
               queries=[dict(attempt=int(m[1]), misses=[int(m[2]), int(m[3])],
                             idle=[int(m[4]), int(m[5])], result=int(m[6])) for m in attempts],
               limits_records=data.count(b"T733 pen: limits project="),
               hid_ready_records=data.count(b"T733 pen: IOHIDEventDriver ready irq=39 "))
    return dict(se10=report, w9021=pen, gpio_stop_errors=data.count(b"NativeGeniI2c: GPIO stop="))


def adsp(data, version):
    mode = 1 + sum(version >= v for v in (70, 71, 73, 74, 76, 77, 78, 79, 80, 81, 82, 83, 84, 86, 87))
    enabled = option(data, b"t733-adsp-info", str(mode).encode())
    rows = counters(data, b"T733 ADSP meta ",
                    rb"status=([0-9]) bytes=(\d+) in=(\d+) out=(\d+) desc=(\d+) tx=(\d+) rx=(\d+) "
                    rb"pending=(\d+)/(\d+) published=(\d+) kernels=(\d+) slave=([0-9a-f]+) master=([0-9a-f]+)")
    if not rows:
        return dict(observation="not_observed" if enabled else "not_requested")
    if not enabled or len(rows) != 1 or b"T733 pen: ldoc13 " in data[:rows[0].start()]:
        raise ValueError("unexpected ADSP observer order")
    m = rows[0]
    code, size, inbound, outbound, desc, tx, rx, tp, rp, published, kernels = map(int, m.groups()[:11])
    slave, master = int(m[12], 16), int(m[13], 16)
    if code:
        if any((size, inbound, outbound, desc, tx, rx, tp, rp, published, kernels, slave, master)):
            raise ValueError("ADSP error with nonempty metadata")
        return dict(observation=("ok", "unmapped", "header", "table", "missing", "partition",
                                 "allocation", "smp2p", "ring", "changing")[code], status=code)
    present = int(bool(inbound)) | (int(bool(outbound)) << 1)
    if (not 32 <= size <= (2 << 20) - 8192 or size % 8 or desc not in (0, 32)
            or inbound not in (0, 340) or outbound not in (0, 340)
            or sum(n + 16 for n in (inbound, outbound, desc, tx, rx) if n) > size - 32
            or published & ~present or kernels & ~published
            or slave & ~0x8f or master & ~1 or (slave and not kernels & 1) or (master and not kernels & 2)):
        raise ValueError("inconsistent ADSP partition or SMP2P summary")
    for length, pending in ((tx, tp), (rx, rp)):
        if (length and (length < 16 or length % 8)) or pending % 8 or (pending and (not desc or pending >= length)):
            raise ValueError("inconsistent ADSP queue summary")
    # Neither retained kernel flags nor queue data establish live service.
    return dict(observation="stable_metadata", status=code, partition_bytes=size, inbound=inbound,
                outbound=outbound, descriptor=desc, tx=tx, rx=rx, tx_pending=tp if desc and tx else None,
                rx_pending=rp if desc and rx else None, published=published, kernels=kernels,
                slave=slave if kernels & 1 else None, master=master if kernels & 2 else None)


def adsp_rails(data, version, meta):
    arc = counters(data, b"T733 ADSP arc ",
                   rb"rc=([0-7])(?: lcx=([a-f0-9]+)/(\d+)/(\d+)/(\d+) lmx=([a-f0-9]+)/(\d+)/(\d+)/(\d+))?")
    if not arc:
        if version >= 54 and "status" in meta:
            raise ValueError("missing ADSP resource summary")
        return
    if (len(arc) != 1 or version < 54 or "status" not in meta or
            arc[0].start() < data.index(b"T733 ADSP meta ") or
            b"T733 pen: ldoc13 " in data[:arc[0].start()]):
        raise ValueError("unexpected ADSP resource summary")
    record = arc[0]
    rc = int(record[1])
    if (not rc) != (record[2] is not None):
        raise ValueError("inconsistent ADSP resource summary")
    meta["arc"] = out = dict(rc=rc)
    if rc:
        return
    for name, k in (("lcx", 2), ("lmx", 6)):
        address = int(record[k], 16)
        count, selector, level = (int(record[k+i]) for i in (1, 2, 3))
        if (address >> 16 != 3 or address & 3 or not 0 <= selector < count <= 16
                or not 384 <= level <= 65535):
            raise ValueError("invalid LPI level mapping")
        out[name] = dict(address=address, count=count, selector=selector, level=level)
    if out["lcx"]["address"] == out["lmx"]["address"]:
        raise ValueError("overlapping LPI resources")


def adsp_requests(data, version, meta):
    slots = counters(data, b"T733 ADSP slot ", rb"initial=([0-3]) prior=([0-2])")
    images = counters(data, b"T733 ADSP image ",
                      rb"rc=([0-7]) files=(\d+) subpage=(\d+) holes=(\d+) free=([01]) "
                      rb"edge=([01]) gap=(\d+) qmp=([01]) buffer=([0-7]) closed=([01])")
    rows = counters(data, b"T733 ADSP lpi ",
                    rb"rc=(-?\d+) sent=([0-8]) done=([0-8]) clean=([0-8]) idle=([01]) "
                    rb"seen=([a-f0-9]) tagged=([a-f0-9]) other=([a-f0-9]) "
                    rb"cx=(\d+)/(\d+) mx=(\d+)/(\d+)")
    if len(slots) != (len(rows) if version >= 71 else 0) or len(images) > int(version >= 71 and bool(rows)):
        raise ValueError("unexpected ADSP preparation records")
    if not rows:
        if version >= 70:
            meta["requests"] = dict(observation="not_observed")
        return
    row, = rows
    prefix = data[:row.start()]
    prereq = (b"T733 ADSP arc rc=0 lcx=30030/7/6/384 lmx=30040/7/6/384",
              b"T733 pen: rail active=1 mv=3300 en=1 mode=7", b"T733 WLAN state=2 channels=",
              b"T733 FIFO7: rc=0 step=7 ", b"T733 BTVR: rc=0 io=0/0 ipa=0/0 asd=0/0",
              b"T733 BTREQ: rc=0 done=9 refs=9 idle=1 flags=0 other=0",
              b"T733 BTREQ: mode=0/0/0 b1=0/0 b7=0/0 b8=0/0")
    places = [prefix.find(k) for k in prereq]
    if (version < 70 or any(prefix.count(k) != 1 for k in prereq) or places != sorted(places) or
            any(k in prefix for k in (b"T733 HCI: ", b"T733 BTPWR: ", b"T733 WLAN return_ready=")) or
            any(meta.get(k) != v for k, v in dict(status=0, partition_bytes=196608, inbound=0,
                outbound=0, descriptor=32, tx=16384, rx=0, tx_pending=0, published=0, kernels=0).items())):
        raise ValueError("unexpected LPI request order or baseline")
    rc, sent, done, clean, idle = map(int, row.groups()[:5])
    seen, tagged, other = (int(k, 16) for k in row.groups()[5:8])
    cx, cx2, mx, mx2 = map(int, row.groups()[8:])
    values = [cx, mx, cx2, mx2]
    n = seen.bit_count()
    invalid = [i for i, v in enumerate(values) if v > 6 or (tagged | other) & (1 << i)]
    changed = [i for i in range(2, n) if values[i] != values[i-2]]
    if (rc not in (0, -5, -11, -16, -17, -22, -33, -34, -35, -36, -60) or
            not 0 <= clean <= done <= sent <= clean + 1 or (idle and sent != clean) or
            (sent > done) != (rc == -60) or (done > clean and rc != -5) or
            seen != (1 << n) - 1 or not 2*n <= clean <= 2*n + 2 or (tagged | other) & ~seen or
            any(values[n:]) or max(values) > 15 or invalid != ([n-1] if rc == -33 else []) or
            (rc == -36 and (invalid or changed != [n-1])) or (changed and rc not in (-33, -36)) or
            (rc in (-33, -36) and (n == 0 or clean != 2*n)) or
            (not rc and (not idle or n != 4 or sent != 8)) or
            (not idle and any(k in data[row.end():] for k in
                              (b"T733 HCI: ", b"T733 BTPWR: ", b"T733 WLAN return_ready=1")))):
        raise ValueError("inconsistent LPI request completion or field masks")
    meta["requests"] = requests = dict(observation="stable_requests" if not rc else "stopped", rc=rc,
                                       sent=sent, done=done, cleaned=clean, released=bool(idle),
                                       seen=seen, bit31=tagged, outside_mask=other,
                                       lcx=values[:n:2], lmx=values[1:n:2])
    if slots:
        slot, = slots
        initial, prior = map(int, slot.groups())
        if (not places[-1] < slot.start() < row.start() or
                (not initial and (prior or sent or rc != -16)) or
                ((initial == 3 or prior == 2) and (rc != -17 or sent))):
            raise ValueError("inconsistent LPI slot state")
        requests.update(initial=initial, prior=prior)
    if not images:
        return
    image, = images
    code, files, subpage, holes, free, edge, gap, qmp, buffer, closed = map(int, image.groups())
    if (not idle or image.start() <= row.end() or
            any(m in data[:image.start()] for m in (b"T733 HCI: ", b"T733 BTPWR: ")) or
            (files, subpage, holes) != ((0, 0, 0) if code else (32, 6, 629344)) or
            (not edge and gap) or (edge and (gap % 8 or not 360 <= gap < 196608 - 16384)) or
            (buffer != 7) != bool(not code and free and edge and qmp) or
            (not closed and buffer in (1, 2, 3, 7))):
        raise ValueError("inconsistent ADSP image preparation")
    meta["image"] = dict(rc=code, parts=files, subpage=subpage, holes=holes,
                         unmanaged=bool(free), outbound_room=bool(edge), available_bytes=gap,
                         mailbox_idle=bool(qmp), buffer=buffer, released=bool(closed),
                         prepared=bool(not buffer and closed))


def adsp_edge(data, version, meta):
    edges = counters(data, b"T733 ADSP edge ",
                     rb"rc=(\d+) locked=([01]) committed=([01]) verified=([01]) released=([01]) "
                     rb"notified=([01]) bytes=(0|340) published=([0-3]) kernels=([0-3])")
    if not edges:
        return
    edge, = edges
    previous = data[:edge.start()]
    requests = meta.get("requests", {})
    if (version < 73 or not meta.get("image", {}).get("prepared") or
            requests.get("rc") != 0 or requests["lcx"] != [0, 0] or requests["lmx"] != [0, 0] or
            previous.count(b"T733 ADSP image ") != 1 or
            any(p in previous for p in (b"T733 HCI: ", b"T733 BTPWR: ", b"T733 WLAN return_ready="))):
        raise ValueError("unexpected ADSP publication order")
    rc, lock, commit, check, release, send, size, published, kernels = map(int, edge.groups())
    if (rc > 11 or not send <= check <= commit <= lock or (not rc) != bool(send) or
            (1 <= rc <= 4) != (not lock) or (rc < 10) != bool(release) or
            (rc < 10 and commit != int(rc in (0, 8, 9))) or
            (not commit and (size or published or kernels)) or kernels & ~published or
            (check and (size, published, kernels) != (340, 2, 2)) or
            (check and rc not in (0, 10, 11)) or
            (not release and b"T733 WLAN return_ready=1" in data[edge.end():])):
        raise ValueError("inconsistent ADSP publication")
    meta["edge"] = dict(rc=rc, acquired=bool(lock), committed=bool(commit), verified=bool(check),
                        released=bool(release), notified=bool(send), size=size, published=published,
                        kernels=kernels)


def adsp_proxy(data, version, meta):
    caps = counters(data, b"T733 ADSP support ",
                    rb"calls=([a-f0-9]+) available=([a-f0-9]+) queried=([01]) supported=([01]) "
                    rb"transport=(-?\d+) pending=([01]) resumes=(\d+) busy=(\d+)")
    proxy = counters(data, b"T733 ADSP proxy ",
                     rb"rc=(-?\d+) step=([1-5]) used=([01]) undo=(-?\d+) safe=([01]) "
                     rb"qmp=([012])/([012]) slow=([0-3]) xo=([0-7]) sent=(\d+)/(\d+) clean=(\d+)/(\d+)")
    votes = counters(data, b"T733 ADSP vote ",
                     rb"up=([0-3]) held=([0-3]) down=([0-3]) restored=([0-3]) checks=([a-f0-9]) "
                     rb"tagged=([a-f0-9]) other=([a-f0-9]) cx=(\d+)/(\d+) mx=(\d+)/(\d+)")
    classes = counters(data, b"T733 ADSP query ", rb"adsp=([0-5]) wpss=([0-5]) active=([01])")
    if (not len(votes) == len(proxy) <= len(caps) <= int(version >= 74) or
            len(classes) != (len(caps) if version >= 75 else 0)):
        raise ValueError("unexpected ADSP proxy records")
    if not caps:
        return
    cap, = caps
    calls, available = (int(k, 16) for k in cap.groups()[:2])
    queried, supported, transport, pending, resumes, busy = map(int, cap.groups()[2:])
    a = w = live = 0
    if classes:
        q, = classes
        a, w, live = map(int, q.groups())
        if (q.start() <= cap.end() or bool(a) != bool(queried) or (w and (not a or a == 4)) or
                bool(supported) != (a in (2, 3)) or (a and bool(transport) != (4 in (a, w))) or
                (proxy and (q.end() >= proxy[0].start() or not w or not live or transport))):
            raise ValueError("inconsistent PIL query classification")
        labels = ("unqueried", "zero", "one", "other_positive", "transport_error", "negative")
        meta["query"] = dict(adsp=labels[a], wpss=labels[w], active=bool(live))
    n = calls.bit_count() + queried + bool(w)
    if (meta.get("edge", {}).get("rc") != 0 or data.index(b"T733 ADSP edge ") >= cap.start() or
            calls not in (0, 2, 6, 38, 102, 230) or available & ~calls or
            (queried and not available & 128) or (supported and (not queried or (transport and not w))) or
            bool(pending) != (transport == 1) or resumes > 4096*n or busy > 20*n or
            any(p in data[:cap.start()] for p in (b"T733 BTPWR: ", b"T733 HCI: "))):
        raise ValueError("invalid ADSP platform support report")
    meta["support"] = dict(called=calls, available=available, queried=bool(queried),
                           supported=bool(supported), transport=transport, pending=bool(pending),
                           resumes=resumes, busy=busy)
    if not proxy:
        return
    p, = proxy
    vote, = votes
    rc, step, used, undo, safe, issued, consumed, slow, clock, rs, ws, rd, wd = map(int, p.groups())
    up, held, down, restored, checks, tagged, other = (int(k, 16) for k in vote.groups()[:7])
    cx, cx2, mx, mx2 = map(int, vote.groups()[7:])
    values = (cx, mx, cx2, mx2)
    confirmed = sum(1 << i for i, x in enumerate(values)
                    if checks & (1 << i) and not other & (1 << i) and x == (6 if i < 2 else 0))
    if ((not supported and version < 75) or available != 230 or not cap.end() < p.start() < vote.start() or
            any(k in data[:vote.start()] for k in (b"T733 BTPWR: ", b"T733 HCI: ")) or
            held & ~up or down & ~up or restored & ~down or up not in (0, 1, 3) or
            (up == 3 and not held & 1) or not consumed <= issued <= consumed+1 or
            slow & ~((1 << consumed)-1) or (up and not consumed) or
            (issued == 2 and restored != up) or (other | tagged) & ~checks or
            checks & ~(up | down << 2) or confirmed != held | restored << 2 or
            any(x > 15 or (x and not checks & (1 << i)) for i, x in enumerate(values)) or
            not rd <= rs <= rd+1 or not wd <= ws <= wd+1 or bool(used) != (not rc) or
            (used and (step != 5 or held != 3 or clock & 3 != 3)) or
            (safe and (rs != rd or ws != wd or restored != up or issued != consumed or issued == 1)) or
            (not safe and b"T733 WLAN return_ready=1" in data[vote.end():]) or
            (not rc and not undo and (version < 76 or safe or b"T733 ADSP session " not in data) and
             (not safe or clock != 7 or slow or checks != 15))):
        raise ValueError("inconsistent ADSP proxy cycle")
    meta["proxy"] = dict(rc=rc, step=step, acquired=bool(used), undo=undo, safe=bool(safe),
                         issued=issued, consumed=consumed, slow=slow, clock=clock,
                         sent=[rs, ws], clean=[rd, wd], up=up, held=held, down=down, restored=restored,
                         checks=checks, tagged=tagged, outside_mask=other, lcx=[cx, cx2], lmx=[mx, mx2])


def adsp_session(data, version, meta):
    starts = counters(data, b"T733 ADSP begin ", rb"op=([1256])")
    calls = counters(data, b"T733 ADSP pas ",
                     rb"op=([1256]) transport=(-?\d+) rc=(-?\d+) pending=([01]) resumes=(\d+) busy=(\d+)")
    image = counters(data, b"T733 ADSP image_load ",
                     rb"step=([1-9]) prepared=([01]) mapped=([01]) segments=(\d+) copied=(\d+) zero=(\d+) closed=([01])")
    peer = counters(data, b"T733 ADSP peer ",
                    rb"samples=(\d+) changing=(\d+) bad=(\d+) seen=([0-7]) bits=([a-f0-9]+) rx=(\d+) "
                    rb"queued=(\d+) feature=([01]) restarts=([01])")
    timing = counters(data, b"T733 ADSP timing ",
                      rb"init=(\d+) load=(\d+) auth=(\d+) faults=([a-f0-9]+)")
    halt = counters(data, b"T733 ADSP halt ",
                    rb"ready=([01]) ms=(\d+) request=([01]) ack=([01]) clear=([01]) wait=(\d+) kicks=(\d+)")
    session = counters(data, b"T733 ADSP session ",
                       rb"rc=(-?\d+) sent=([a-f0-9]+) completed=([a-f0-9]+) pending=([01]) released=([01])")
    if (not len(starts) == len(calls) <= 4 or
            not len(image) == len(peer) == len(timing) == len(halt) == len(session) <= int(version >= 76)):
        raise ValueError("incomplete ADSP launch records")
    power = meta.get("proxy", {})
    if not session:
        if calls or (version >= 76 and power.get("acquired")):
            raise ValueError("missing ADSP session report")
        return
    if not power.get("acquired") or meta.get("query") != dict(adsp="zero", wpss="zero", active=True):
        raise ValueError("ADSP load without power or reference")
    prior = data.index(b"T733 ADSP query ")
    operations = []
    sent = complete = interrupted = 0
    for start, reply in zip(starts, calls):
        op, transport, result, pending, resumes, busy = map(int, reply.groups())
        if (interrupted or int(start[1]) != op or not prior < start.start() < reply.start() or
                (sent & (1 << op)) or (op != 6 and (sent != complete or complete != {1:0, 2:2, 5:6}[op])) or
                (op == 6 and not complete & 2) or resumes > 4096 or busy > 20 or
                (transport and result) or bool(pending) != (transport == 1)):
            raise ValueError("ADSP call order or transport mismatch")
        prior = reply.end()
        interrupted = pending
        sent |= 1 << op
        if not transport and not result:
            complete |= 1 << op
        operations.append(dict(op=op, transport=transport, rc=None if transport else result,
                               resumes=resumes, busy=busy, pending=bool(pending)))
    for group in (image, peer, timing, halt, session):
        if group[0].start() <= prior:
            raise ValueError("unexpected ADSP release sequence")
        prior = group[0].end()
    if prior >= data.index(b"T733 ADSP proxy "):
        raise ValueError("ADSP supply released before PAS result")
    step, prepared, mapped, segments, copied, zero, closed = map(int, image[0].groups())
    samples, changing, bad, seen, bits, rx, queued, feature, restarts = (
        int(k, 16 if i == 4 else 10) for i, k in enumerate(peer[0].groups()))
    init_ms, load_ms, auth_ms = map(int, timing[0].groups()[:3])
    faults = int(timing[0][4], 16)
    ready, delay, request, ack, clear, wait, kicks = map(int, halt[0].groups())
    rc, reported, finished, pending, released = (
        int(k, 16 if i in (1, 2) else 10) for i, k in enumerate(session[0].groups()))
    full = (segments, copied, zero) == (34, 23372929, 51495199)
    if (sent != reported or complete != finished or interrupted != pending or
            bool(released) != (not pending and (not complete & 2 or bool(complete & 64))) or
            (closed and not released) or (released and not power["safe"] and not power["undo"]) or
            (not released and
                (power["safe"] or power["down"] or power["issued"] != 1 or power["clock"] != 3)) or
            (sent and not prepared) or (mapped and not complete & 4) or
            (segments and not mapped) or (not segments and (copied or zero)) or
            segments > 34 or copied > 23372929 or zero > 51495199 or (sent & 32 and not full) or
            (step >= 7) != bool(complete & 32) or (samples and step < 7)):
        raise ValueError("inconsistent ADSP loader or release report")
    if (changing + bad > samples or faults & ~0x1fe or bool(bad) != bool(faults) or
            bits & ~0x8f or (seen & 2 and not seen & 1) or (bits and not seen & 2) or
            bool(rx) != bool(seen & 4) or rx > 196608 or rx % 8 or (queued and (queued >= rx or queued % 8)) or
            (restarts and not feature) or (ready and (not bits & 2 or samples - changing - bad < 2)) or
            (not ready and delay) or (ack and (not request or not bits & 8)) or
            (request and step != 9) or (not request and wait) or kicks > 4 or
            (not rc and (step != 9 or complete != 0x66 or not closed or not ready or
                         bits & 1 or not request or not ack or not clear or kicks < 2))):
        raise ValueError("inconsistent ADSP endpoint or stop report")
    meta["session"] = dict(rc=rc, sent=sent, completed=complete, pending=bool(pending),
        released=bool(released), operations=operations, step=step, prepared=bool(prepared),
        mapped=bool(mapped), segments=segments, copied=copied, zero=zero, closed=bool(closed),
        samples=samples, changing=changing, bad=bad, seen=seen, bits=bits, rx=rx, queued=queued,
        feature=feature, restarts=restarts, faults=faults, init_ms=init_ms, load_ms=load_ms,
        auth_ms=auth_ms, ready=bool(ready), ready_ms=delay, request=bool(request),
        ack=bool(ack), clear=bool(clear), wait_ms=wait, kicks=kicks)


def adsp_link(data, version, meta):
    link = counters(data, b"T733 ADSP glink ",
                    rb"rc=(-?\d+) polls=(\d+) changing=(\d+) size=(\d+) peak=(\d+) "
                    rb"cmd=(\d+) version=(\d+) features=([a-f0-9]+) chosen=([01])")
    channels = counters(data, b"T733 ADSP channels ",
                        rb"sent=([01]) ack=([01]) drained=([01]) kicks=(\d+) tx=(\d+) rx=(\d+) "
                        rb"opens=(\d+) kinds=([a-f0-9]+) next=(\d+)")
    dsp = meta.get("session")
    if len(link) != len(channels) or len(link) != int(version >= 77 and bool(dsp)):
        raise ValueError("unexpected number of ADSP GLINK reports")
    if not link:
        return
    row, = link
    ch, = channels
    rc, polls, changing, size, peak, cmd, ver, features, chosen = (
        int(v, 16 if i == 7 else 10) for i, v in enumerate(row.groups()))
    sent, ack, drained, kicks, tx, rx, opens, kinds, after = (
        int(v, 16 if i == 7 else 10) for i, v in enumerate(ch.groups()))
    if (not data.index(b"T733 ADSP timing ") < row.start() < ch.start() < data.index(b"T733 ADSP halt ") or
            not changing <= polls <= dsp["samples"] or (polls and not dsp["ready"]) or
            (size and (size != dsp["rx"] or size < 32)) or (peak and (peak > size - 16 or peak % 8)) or
            max(cmd, ver, after) > 65535 or features > 0xffffffff or
            (sent and (not size or peak < 8 or cmd or ver != 1 or chosen != features & 1)) or
            (not sent and (ack or drained or opens)) or kicks != sent or
            (not rc and (tx != 16 * sent or rx not in ((8, 16) if sent else (0,)))) or
            (not rc and rx == 16 and not ack) or (rc and dsp["rc"] != -78) or
            (not dsp["rc"] and not (sent and ack and drained)) or
            opens > 32 or kinds & ~(255 if version >= 80 else 63) or
            bool(opens) != bool(kinds) or kinds.bit_count() > opens):
        raise ValueError("inconsistent ADSP version or OPEN observations")
    meta["transport"] = dict(rc=rc, polls=polls, changed=changing, size=size, peak=peak, command=cmd,
        version=ver, features=features, chosen=chosen, sent=bool(sent), ack=bool(ack),
        drained=bool(drained), kicks=kicks, tx=tx, rx=rx, opens=opens, kinds=kinds,
        ipcrtr=bool(kinds & 1), ssr=bool(kinds & 2), apr_apps2=bool(kinds & 4),
        pmic_control=bool(kinds & 8), pmic_log=bool(kinds & 16), other=bool(kinds & 32), next=after)
    if version >= 80:
        meta["transport"].update(fastrpc=bool(kinds & 64), apr_audio=bool(kinds & 128))


def adsp_domains(data, version, meta):
    asks = counters(data, b"T733 ADSP domains ",
                    rb"rc=(-?\d+) found=([01]) sent=([0-3]) ack=([0-3]) start=(\d+) first=(\d+) "
                    rb"last=(\d+) packets=(\d+) replies=([0-3])")
    result = counters(data, b"T733 ADSP states ",
                      rb"valid=([0-7]) root=([01])/(\d+)/([0-4]) sensor=([01])/(\d+)/([0-4]) "
                      rb"audio=([01])/(\d+)/([0-4])")
    release = counters(data, b"T733 ADSP unbind ",
                       rb"pending=(\d+) resume=(\d+) ack=(\d+) sent=([01]) done=([01])")
    if not len(asks) == len(result) == len(release) == int(version >= 83 and bool(meta.get("session"))):
        raise ValueError("unexpected ADSP domain record count")
    if not asks:
        return
    if not data.index(b"T733 ADSP avs ") < asks[0].start() < result[0].start() < release[0].start() < data.index(b"T733 ADSP halt "):
        raise ValueError("misordered ADSP service state")
    rc, found, sent, ack, start, first, last, packets, replies = map(int, asks[0].groups())
    valid, *entries = map(int, result[0].groups())
    pending, resume, resumed, drop, dropped = map(int, release[0].groups())
    if (ack > sent or replies > min(sent, packets) or (not rc and packets != replies) or
            bool(sent) != bool(start) or bool(first) != bool(packets) or bool(last) != bool(sent) or
            (sent and (start < 5500 or last < start+200*(sent-1) or last >= 9500)) or
            (packets and (first < start or not sent)) or pending + resume > packets or resumed > resume or
            dropped > drop or drop > ack or (not rc and drop and replies != 3)):
        raise ValueError("inconsistent ADSP domain exchange")
    states = ("absent", "down", "up", "early_down", "uninitialized")
    domains = {}
    for i, name in enumerate(("root", "sensor", "audio")):
        status, error, state = entries[3*i:3*i+3]
        if (bool(valid & (1 << i)) != bool(state) or (status and state) or error > 65535 or
                (not status and error) or (i >= replies and (status or error or state))):
            raise ValueError("inconsistent ADSP domain state")
        domains[name] = dict(status=status, error=error, state=states[state], replied=i < replies)
    meta["domains"] = dict(rc=rc, found=bool(found), sent=sent, delivered=ack, start_ms=start,
                           first_ms=first, last_ms=last, packets=packets, replies=replies,
                           valid=valid, states=domains, pending=pending, resume=resume, resumed=resumed,
                           drop=bool(drop), dropped=bool(dropped))


def adsp_lookup(data, version, meta, close):
    asks = counters(data, b"T733 ADSP lookup ",
                    rb"rc=(-?\d+) sent=(\d+) ack=(\d+) start=(\d+) first=(\d+) packets=(\d+) "
                    rb"replies=(\d+) fields=([0-7]) bound=([01])")
    results = counters(data, b"T733 ADSP result ",
                       rb"status=(\d+) error=(\d+) result=(\d+) indications=(\d+) events=(\d+) "
                       rb"faults=(\d+) reason=(\d+)")
    lists = counters(data, b"T733 ADSP suid ",
                     rb"lists=(\d+) count=(\d+) discovery=(\d+) answered=([01]) resume=(\d+) ack=(\d+) pending=(\d+)")
    releases = counters(data, b"T733 ADSP release ",
                        rb"sent=([01]) ack=([01]) busy=([0-7]) reuse=(\d+) reopen=([01])")
    types = counters(data, b"T733 ADSP types ",
                     rb"complete=([a-f0-9]+) present=([a-f0-9]+) nul=([a-f0-9]+) last=(\d+) "
                     rb"pending=(\d+) confirm=(\d+) resume=(\d+)")
    names = ("accel", "suid", "timer", "registry", "async", "gyro", "mag", "light")
    matches = counters(data, b"T733 ADSP matches ",
                       b" ".join(k.encode() + rb"=(\d+)" for k in names))
    attributes = counters(data, b"T733 ADSP attrs ",
                          rb"single=([a-f0-9]+) sent=([a-f0-9]+) event=([a-f0-9]+) match=([a-f0-9]+) "
                          rb"first=(\d+) events=(\d+) count=(\d+)")
    availability = counters(data, b"T733 ADSP availability ",
                            rb"known=([a-f0-9]+) available=([a-f0-9]+) classified=([a-f0-9]+) physical=([a-f0-9]+)")
    if not len(attributes) == len(availability) == int(version >= 81 and bool(meta.get("session"))):
        raise ValueError("missing or repeated SSC attribute counters")
    if not len(types) == len(matches) == int(version >= 80 and bool(meta.get("session"))):
        raise ValueError("missing or repeated SSC directory counters")
    if not len(asks) == len(results) == len(lists) == len(releases) == int(
            version >= 79 and bool(meta.get("session"))):
        raise ValueError("missing or repeated SSC client records")
    if not asks:
        return {}
    if not (close and close[0].end() <= asks[0].start() < results[0].start() < lists[0].start() <
            releases[0].start() < data.index(b"T733 ADSP halt ")):
        raise ValueError("SSC record order mismatch")
    code, sent, ack, start, first, packets, replies, fields, bound = map(int, asks[0].groups())
    status, error, result, reports, events, faults, reason = map(int, results[0].groups())
    count, found, discovery, answer, resume, resumed, pending = map(int, lists[0].groups())
    drop, dropped, busy, reuse, reopened = map(int, releases[0].groups())
    domains = meta.get("domains", {})
    other = domains.get("delivered", 0) + domains.get("resumed", 0) + int(domains.get("dropped", False))
    target = len(names) if types else 1
    nattrs = nreported = 0
    goal = target
    if attributes:
        if not matches[0].end() <= attributes[0].start() < availability[0].start() < data.index(b"T733 ADSP halt "):
            raise ValueError("misordered SSC metadata")
        single, requested, received, match, first_attr, nattrs, entries = (
            int(k, 16 if i < 4 else 10) for i, k in enumerate(attributes[0].groups()))
        known, available, classified, physical = (int(k, 16) for k in availability[0].groups())
        singles = [i for i, n in enumerate(matches[0].groups()) if int(n) == 1]
        goal += len(singles)
        nreported = received.bit_count()
        if (single != sum(1 << i for i in singles) or
                requested != sum(1 << i for i in singles[:max(0, sent-target)]) or
                received != sum(1 << i for i in singles[:nreported]) or received & ~requested or
                (match | known | classified) & ~received or available & ~known or physical & ~classified or
                (requested and count != target) or bool(first_attr) != bool(requested) or
                (requested and first_attr < start + 200*target) or (sent and start < 12000) or
                not nreported <= nattrs <= entries <= 96*nattrs or bool(nreported) != bool(nattrs)):
            raise ValueError("inconsistent SSC metadata")
        meta["attributes"] = dict(single=single, requested=requested, received=received, matched=match,
                                  known=known, available=available, classified=classified, physical=physical,
                                  first_ms=first_attr, events=nattrs, entries=entries)
    if (ack > sent or sent > goal or replies > sent or bool(start) != bool(sent) or
            (sent and start < 750) or
            (packets and (not sent or first < start)) or bool(first) != bool(packets) or
            replies + reports > packets or bool(fields & 2) != bool(replies) or
            (fields & 1 and not bound) or (reports and not bound) or
            (not code and (replies + reports != packets or status or error or result or faults)) or
            count + discovery + faults + nattrs > events or events > 16*reports or found > 8*count or
            (found and not count) or bool(answer) != bool(not code and replies == goal and bound and
                       (count == target and ack == count + nreported == goal if types else count > 0)) or
            resumed > resume or resume + pending > packets or dropped > drop or drop > ack or
            (not domains and busy > 4) or reuse > 1 + ack + resumed + dropped + other):
        raise ValueError("inconsistent SSC transaction")
    record = dict(rc=code, sent=sent if types else bool(sent), delivered=ack if types else bool(ack),
                  start_ms=start, first_ms=first,
                  packets=packets, replies=replies, fields=fields, bound=bool(bound), status=status,
                  error=error, result=result, indications=reports, events=events, faults=faults,
                  reason=reason, lists=count, identifiers=found, discovery=discovery, answered=bool(answer),
                  resume=resume, resumed=resumed, pending=pending, drop=bool(drop), dropped=bool(dropped),
                  busy=busy, reused=reuse, reopened=bool(reopened))
    if types:
        if not (releases[0].end() <= types[0].start() < matches[0].start() < data.index(b"T733 ADSP halt ")):
            raise ValueError("misordered SSC type records")
        complete, present, nul, last, flow, confirm, reset = (
            int(k, 16 if i < 3 else 10) for i, k in enumerate(types[0].groups()))
        counts = dict(zip(names, map(int, matches[0].groups())))
        if (count > min(sent, target) or complete != (1 << count)-1 or (present | nul) & ~complete or
                sum(counts.values()) != found or max(counts.values()) > 8 or
                present != sum(1 << i for i, v in enumerate(counts.values()) if v) or
                last < start or bool(last) != bool(sent) or (sent >= 2 and last < 900 + (sent-2)*450) or
                (attributes and sent and (last < start + 200*(sent-1) or first_attr > last)) or
                flow > 10 or confirm != reset + int(flow >= 5) or not 5*reset <= sent-flow <= 10*reset):
            raise ValueError("inconsistent SSC type or flow reports")
        record["flow_reset"] = reset
        meta["types"] = dict(complete=complete, present=present, terminated=nul, last_ms=last,
                             flow=flow, confirm=confirm, reset=reset, matches=counts)
    meta["lookup"] = record
    return record


def adsp_route(data, version, meta):
    route = counters(data, b"T733 ADSP route ",
                     rb"rc=(-?\d+) step=([0-8]) bound=([01]) polls=(\d+) changes=(\d+) count=(\d+) "
                     rb"skipped=(\d+) kicks=(\d+) last=(\d+) peak=(\d+)")
    port = counters(data, b"T733 ADSP port ",
                    rb"accepted=([01]) opened=([01]) offered=(\d+) remote=(\d+) request=([01]) "
                    rb"grant=([01]) grants=(\d+) reject=(\d+) notify=(\d+)")
    hello = counters(data, b"T733 ADSP hello ",
                     rb"sent=([01]) delivered=([01]) received=(\d+) hello=(\d+) version=(\d+) "
                     rb"type=(\d+) length=(\d+) confirm=(\d+)")
    directory = counters(data, b"T733 ADSP directory ",
                         rb"announced=(\d+) active=(\d+) duplicates=(\d+) removed=(\d+) missing=(\d+) "
                         rb"kinds=([a-f0-9]+) ssc=(\d+) major=(\d+)")
    close = counters(data, b"T733 ADSP close ",
                     rb"sent=([01]) ack=([01]) peer=([01]) quiet=([01]) done=([01]) start=(\d+) elapsed=(\d+)")
    dsp = meta.get("session")
    if not len(route) == len(port) == len(hello) == len(directory) == len(close) == int(
            version >= 78 and bool(dsp)):
        raise ValueError("missing or repeated ADSP IPCRTR report")
    adsp_domains(data, version, meta)
    q = adsp_lookup(data, version, meta, close)
    if not route:
        return
    link = meta["transport"]
    if not (data.index(b"T733 ADSP channels ") < route[0].start() < port[0].start() < hello[0].start() <
            directory[0].start() < close[0].start() < data.index(b"T733 ADSP halt ")):
        raise ValueError("ADSP IPCRTR report order mismatch")
    rc, step, bound, polls, changes, count, skipped, kicks, last, peak = map(int, route[0].groups())
    accepted, opened, offered, remote, request, grant, grants, reject, notify = map(int, port[0].groups())
    sent, delivered, received, hellos, proto, kind, size, confirm = map(int, hello[0].groups())
    announced, active, duplicates, removed, missing, kinds, ssc, major = (
        int(v, 16 if i == 5 else 10) for i, v in enumerate(directory[0].groups()))
    closing, ack, peer, quiet, done, start, elapsed = map(int, close[0].groups())
    reopened = q.get("reopened", False)
    d = meta.get("domains", {})
    payloads = q.get("packets", 0) + q.get("flow_reset", 0) + d.get("packets", 0)
    if d and not rc and d["sent"] and (not d["dropped"] or d["sent"] != d["delivered"] or
                                       d["pending"] or d["resume"] != d["resumed"]):
        raise ValueError("ADSP domain client still active on closed channel")
    if ((bound and (link["rc"] or not (link["ack"] and link["drained"] and link["chosen"]
                                     and link["ipcrtr"] and link["size"] == 16384))) or
            (not bound and (polls or count or accepted or kicks)) or changes > polls or
            count > polls or max(skipped, kicks, notify) > count + 2 + q.get("resume", 0) +
            int(q.get("sent", False)) + int(q.get("drop", False)) + d.get("sent", 0) +
            d.get("resume", 0) + int(d.get("drop", False)) +
            (4 if version >= 87 else 3 if version >= 82 else 0) or last > 65535 or
            peak % 8 or peak > 16368 or opened > accepted or offered != 5*opened or
            grant > request or request > opened or delivered > sent or sent > opened or
            (sent and not remote) or (received and not opened) or
            (hellos and proto not in (1, 3)) or (not hellos and proto) or
            active > 128 or kinds & ~31 or bool(kinds & 16) != bool(ssc) or
            ssc > active or major > 255 or (major and ssc != 1) or
            (not rc and (active + duplicates + removed != announced or
                         received != hellos + announced + removed + missing + payloads)) or
            (q and q["sent"] and not (delivered and hellos)) or
            (q and not rc and q["sent"] and (not q["dropped"] or q["busy"] or q["pending"] or
                                             q["resume"] != q["resumed"])) or
            (reopened and (not ack or not peer or quiet or last != 2)) or
            ack > closing or closing > accepted or peer > accepted or quiet > ack or done != quiet + reopened or
            (done and (step != 8 or elapsed < start)) or (not done and elapsed) or
            (not dsp["rc"] and (rc or not done or not delivered or not hellos))):
        raise ValueError("inconsistent ADSP IPCRTR or service report")
    meta["router"] = dict(rc=rc, step=step, bound=bool(bound), polls=polls, changed=changes, frames=count,
        skipped=skipped, kicks=kicks, last=last, peak=peak, accepted=bool(accepted), opened=bool(opened),
        offered=offered, remote_offers=remote, request=bool(request), grant=bool(grant), grants=grants,
        rejected=reject, notifications=notify, sent=bool(sent), delivered=bool(delivered),
        received=received, hellos=hellos, protocol=proto, last_kind=kind, last_size=size, confirms=confirm,
        announced=announced, active=active, duplicates=duplicates, removed=removed, missing=missing,
        kinds=kinds, ssctl=bool(kinds & 1), locator=bool(kinds & 2), notifier=bool(kinds & 4),
        ssc=ssc, ssc_major=major, closing=bool(closing), ack=bool(ack), peer_close=bool(peer),
        quiet=bool(quiet), finished=bool(done), start_ms=start, elapsed_ms=elapsed)


def adsp_audio(data, version, meta):
    setup = counters(data, b"T733 ADSP afeset ", rb"bytes=(\d+) readback=([a-f0-9]+)")
    envelope = counters(data, b"T733 ADSP aferead ", rb"v3=([01]) bytes=(\d+) envelope=([a-f0-9]+)")
    reads = counters(data, b"T733 ADSP audiorx ",
                     rb"kind=([123]) rc=(-?\d+) start=(\d+) end=(\d+) ack=([01]) reuse=([01]) "
                     rb"got=(\d+) status=(\d+) done=([01])")
    headers = counters(data, b"T733 ADSP audiohdr ",
                      rb"kind=([123]) len=(\d+) header=(\d+) version=(\d+) type=([0-3]) flags=([01]) "
                      rb"size=([01]) match=([a-f0-9]+) reply=([0-3]) accepted=([01]) basic=([01])")
    profile = counters(data, b"T733 ADSP tdm ",
                       rb"ready=([01]) fits=([01]) channels=(\d+) rate=(\d+) bits=(\d+) slots=(\d+) "
                       rb"width=(\d+) active=([a-f0-9]+) internal=([01]) sync=([0-2]) delay=([0-2])")
    need = int(version >= 84 and bool(meta.get("session")))
    order = [(1, "ready"), (2, "configuration")]
    if version >= 87:
        order.insert(1, (3, "setup"))
    if (len(profile) != need or not len(reads) == len(headers) == len(order)*need or
            len(setup) != int(version >= 87 and need) or
            len(envelope) != int(version >= 86 and need)):
        raise ValueError("unexpected APR read count")
    if not need:
        return
    positions = [data.index(b"T733 ADSP unbind ")]
    for r, h in zip(reads, headers):
        positions.extend([r.start(), h.start()])
    positions.extend(x.start() for x in setup + envelope + profile)
    positions.append(data.index(b"T733 ADSP halt "))
    if positions != sorted(positions):
        raise ValueError("misordered APR port records")
    running, fits, channels, rate, bits, slots, width, active, internal, sync, delay = (
        int(v, 16 if i == 7 else 10) for i, v in enumerate(profile[0].groups()))
    core, d, apr = meta["avcs"], meta["domains"], meta["apr"]
    allowed = (core["complete"] and core["mask"] & 3 == 3 and core["afe"] == 10 and
               apr["reused"] and d["dropped"] and not d["rc"] and d["replies"] == 3 and
               all(d["states"][name]["state"] == "up" for name in ("root", "audio")))
    total = int(core["accepted"]) + int(core["basic"]) + int(core["complete"])
    audio = dict(running=bool(running), fits=bool(fits))
    v3, query_bytes, mask = 0, 56, 0
    if envelope:
        flag, command_size, matches = envelope[0].groups()
        v3, query_bytes, mask = int(flag), int(command_size), int(matches, 16)
        if not v3 or query_bytes != 52 or mask > 31:
            raise ValueError("inconsistent AFE command envelope")
    earliest = 6100
    for i, (expected, name) in enumerate(order):
        k, rc, start, end, ack, reuse, count, status, done = map(int, reads[i].groups())
        kh, length, header, ver, kind, flags, size, match, reply, accepted, basic = (
            int(v, 16 if j == 7 else 10) for j, v in enumerate(headers[i].groups()))
        total += count
        is_set = expected == 3
        payload = 8 if is_set else (52 + 4*v3 if expected == 2 else 4)
        if (not k == kh == expected or (start and (not allowed or not earliest <= start < 9600)) or
                (not start and (rc or end or ack or count or status or done)) or reuse > ack or
                (end and end < start) or bool(end) != bool(rc or done) or
                accepted + basic + (0 if is_set else done) > count or
                length > 1024 or header > 60 or header % 4 or ver > 15 or match > 127 or
                (not count and any((length, header, ver, kind, flags, size, match, reply, status))) or
                (done and (rc or status or not size or header < 20 or ver > 1 or
                           kind != (0 if version >= 85 and i == 0 else 1) or
                           match != 127 or reply != (2 if is_set else 3) or length != header + payload)) or
                (is_set and ((start and not fits) or (done and not basic) or
                 (basic and (reply != 2 or match != 127 or not size or kind != 1 or
                             length != header + 8 or rc != (-5 if status else 0) or done != int(not status)))))):
            raise ValueError("inconsistent solicited APR reply")
        audio[name] = dict(rc=rc, start_ms=start, end_ms=end, delivered=bool(ack), reused=bool(reuse),
                           received=count, status=status, complete=bool(done), accepted=bool(accepted),
                           basic=bool(basic), length=length, header=header, version=ver, kind=kind,
                           flags=bool(flags), size_match=bool(size), route_match=match, reply=reply)
        allowed = bool(done and reuse and running and fits)
        earliest = end + 200
    if setup:
        packet_size, readback = int(setup[0][1]), int(setup[0][2], 16)
        if packet_size != 92 or readback > 511 or (readback and not audio["configuration"]["complete"]):
            raise ValueError("invalid AFE SET or uncorrelated readback")
        audio["setup"].update(bytes=packet_size, readback=readback, exact=readback == 511)
    if total > apr["received"] or (running and not audio["ready"]["complete"]):
        raise ValueError("APR reads without correlated transport")
    cfg = audio["configuration"]
    if envelope and ((cfg["start_ms"] and not v3) or (cfg["complete"] and mask != 31) or
                     (mask and (cfg["reply"] != 3 or cfg["route_match"] != 127 or
                                not cfg["size_match"] or cfg["length"] < cfg["header"] + 20))):
        raise ValueError("uncorrelated AFE parameter header")
    audio["query"] = dict(version=3 if v3 else 2, bytes=query_bytes,
                          envelope_match=mask if envelope else None)
    if audio["configuration"]["complete"]:
        if (not 1 <= channels <= 8 or not 8000 <= rate <= 384000 or bits not in (16, 24) or
                not 1 <= slots <= 32 or width not in (16, 24, 32) or width < bits or
                active >> slots or active.bit_count() != channels):
            raise ValueError("invalid audio TDM profile")
        if setup:
            known = [True, channels == 2, rate == 48000, bits == 24, sync == 0,
                     internal == 1 and slots == 8, None, delay == 1 and width == 32, active == 3]
            if any(bool(readback & (1 << i)) != value for i, value in enumerate(known) if value is not None):
                raise ValueError("readback flags disagree with reported TDM fields")
        audio["tdm"] = dict(channels=channels, rate=rate, bits=bits, slots=slots, width=width,
                            active=active, internal=bool(internal), sync=sync, delay=delay,
                            calculated_hz=rate*slots*width)
    elif any((channels, rate, bits, slots, width, active, internal, sync, delay)):
        raise ValueError("audio parameters without a complete reply")
    meta["audio"] = audio


def adsp_endpoints(data, version, meta):
    endpoints = counters(data, b"T733 ADSP endpoint ",
                         rb"kind=([12]) rc=(-?\d+) accepted=([01]) opened=([01]) offered=(\d+) "
                         rb"remote=(\d+) grants=(\d+) denied=(\d+)")
    traffic = counters(data, b"T733 ADSP traffic ",
                       rb"kind=([12]) request=([01]) grant=([012]) sent=([01]) ack=([01]) reuse=([01]) received=(\d+)")
    closes = counters(data, b"T733 ADSP disconnect ",
                      rb"kind=([12]) closing=([01]) ack=([01]) peer=([01]) reopen=([01])")
    core = counters(data, b"T733 ADSP avcs ",
                    rb"rc=(-?\d+) start=(\d+) end=(\d+) accepted=([01]) basic=([01]) status=(\d+) done=([01])")
    table = counters(data, b"T733 ADSP avs ",
                     rb"services=(\d+) mask=([a-f0-9]+) afe=(\d+) asm=(\d+) adm=(\d+)")
    headers = counters(data, b"T733 ADSP aprheader ",
                       rb"len=(\d+) header=(\d+) version=(\d+) type=([0-3]) flags=([01]) size=([01]) "
                       rb"match=([a-f0-9]+) reply=([0-3])")
    need = int(version >= 82 and bool(meta.get("session")))
    if (not len(endpoints) == len(traffic) == len(closes) == 2*need or
            not len(core) == len(table) == need or len(headers) != int(version >= 83 and need)):
        raise ValueError("unexpected GLINK service report count")
    if not need:
        return
    pos = data.index(b"T733 ADSP availability ")
    for i, name in enumerate(("fastrpc", "apr")):
        if not pos < endpoints[i].start() < traffic[i].start() < closes[i].start():
            raise ValueError("GLINK service report order mismatch")
        pos = closes[i].start()
        k, rc, accepted, opened, offered, remote, grants, denied = map(int, endpoints[i].groups())
        kt, req, grant, sent, ack, reuse, got = map(int, traffic[i].groups())
        kc, closing, closed, peer, reopen = map(int, closes[i].groups())
        if (not k == kt == kc == i+1 or opened > accepted or offered != 5*opened or
                remote > 128 or (not accepted and remote) or (not opened and (got or grants or denied)) or
                bool(grant) > req or req > opened or reuse > ack or ack > sent or sent > opened or
                (not i and (req or sent)) or (grant == 2 and sent) or closed > closing or
                closing > accepted or peer > closing or reopen > min(peer, closed) or
                (not meta["router"]["rc"] and (rc or (accepted and not (closed and peer))))):
            raise ValueError("inconsistent GLINK endpoint state")
        meta[name] = dict(rc=rc, accepted=bool(accepted), opened=bool(opened), offered=offered,
                          remote_offers=remote, grants=grants, denied=denied, request=bool(req),
                          grant=grant, sent=bool(sent), ack=bool(ack), reused=bool(reuse), received=got,
                          closing=bool(closing), closed=bool(closed), peer_close=bool(peer), reopened=bool(reopen))
    if not pos < core[0].start() < table[0].start() < data.index(b"T733 ADSP halt "):
        raise ValueError("misordered APR core result")
    rc, start, end, accepted, basic, status, done = map(int, core[0].groups())
    services, mask, afe, asm, adm = (int(v, 16 if i == 1 else 10) for i, v in enumerate(table[0].groups()))
    apr = meta["apr"]
    if (bool(start) != apr["sent"] or (start and not 750 <= start < (3500 if version >= 83 else 2000)) or
            (end and end < start) or (status and not basic) or (done and not end) or
            accepted + basic + done > apr["received"] or bool(services) != bool(done) or
            services > 25 or mask & ~15 or mask.bit_count() > services or (afe and not mask & 2) or
            (asm and not mask & 4) or (adm and not mask & 8)):
        raise ValueError("inconsistent APR service version report")
    meta["avcs"] = dict(rc=rc, start_ms=start, end_ms=end, accepted=bool(accepted), basic=bool(basic),
                        status=status, complete=bool(done), services=services, mask=mask, afe=afe, asm=asm, adm=adm)
    if headers:
        if not table[0].start() < headers[0].start() < data.index(b"T733 ADSP domains "):
            raise ValueError("misordered APR header")
        length, header, ver, kind, flags, size, match, reply = (
            int(v, 16 if i == 6 else 10) for i, v in enumerate(headers[0].groups()))
        if (length > 1024 or header > 60 or header % 4 or ver > 15 or match > 127 or
                (not apr["received"] and any((length, header, ver, kind, flags, size, match, reply))) or
                (done and (rc or not start or not apr["ack"] or not size or header < 20 or ver > 1 or
                           kind != 1 or match != 127 or reply != 3 or length != header + 20 + services*12))):
            raise ValueError("inconsistent APR reply layout")
        meta["avcs"]["header"] = dict(length=length, bytes=header, version=ver, kind=kind,
                                      flags=bool(flags), size_match=bool(size), route_match=match, reply=reply)


def adc_pads(data, start, version):
    pads = counters(data, b"T733 adc7: pad=",
                    rb"([234]) route=(-?\d+) cmd=(-?\d+) ee=(\d+) owner=(\d+) "
                    rb"registered=([01]) read=([01]) rc=(-?\d+) enabled=(-1|[01])")
    if [m[1] for m in pads] != [b"2", b"3", b"4"] or pads[0].start() < start:
        raise ValueError("missing, repeated or misplaced PM7325 pad")
    result = {}
    for match in pads:
        pin, route, cmd, ee, owner, registered, read, rc, enabled = map(int, match.groups())
        allowed = route == 0 and cmd >= 0 and ee == owner == 0 and not registered
        if version >= 54:
            allowed = allowed and pin < 4 and cmd == 129 + pin
        if (not -1 <= cmd < 1024 or max(ee, owner) > 255 or read != allowed
                or (not read and rc) or (enabled >= 0) != (read and rc == 0)):
            raise ValueError("inconsistent PM7325 pad status")
        result[str(pin)] = dict(route_rc=route, command=cmd, ee=ee, write_owner=owner,
                                registered=bool(registered), read=bool(read), rc=rc if read else None,
                                enabled=bool(enabled) if enabled >= 0 else None)
    return result


def pad_controls(data, pads):
    records = counters(data, b"T733 thermal: pin=",
                       rb"([23]) rc=(-?\d+)(?: sub=([a-f0-9]{1,2}) mode=([a-f0-9]{1,2}) "
                       rb"vin=([a-f0-9]{1,2}) pull=([a-f0-9]{1,2}) in=([a-f0-9]{1,2}) "
                       rb"src=([a-f0-9]{1,2}) out=([a-f0-9]{1,2}) en=([a-f0-9]{1,2}) "
                       rb"irq=(-?\d+) owner=(\d+) mask=([a-f0-9]{1,2}) latch=([a-f0-9]{1,2}))?")
    allowed = [k for k in ("2", "3") if pads[k]["enabled"] is not None
               and pads[k]["command"] == 129 + int(k)]
    if [row[1].decode() for row in records] != allowed:
        raise ValueError("Unexpected ADC7 pad diagnostics")
    for m in records:
        pin = m[1].decode()
        if not (data.index(b"T733 adc7: pad=" + m[1]) < m.start()
                < data.index(b"T733 adc7: pad=" + str(int(pin)+1).encode())):
            raise ValueError("Misplaced ADC7 pad diagnostics")
        rc = int(m[2])
        if (not rc) != (m[3] is not None):
            raise ValueError("Invalid ADC7 pad readback")
        pads[pin]["controls"] = fields = dict(rc=rc)
        if rc:
            continue
        sub, mode, vin, pull, in_ctl, src, out, en = (int(v, 16) for v in m.groups()[2:10])
        irq, owner = int(m[11]), int(m[12])
        if (bool(en & 128) != pads[pin]["enabled"] or not -1 <= irq < 1024
                or owner > 255 or (irq == -1) != (owner == 255)):
            raise ValueError("Changed ADC7 pad enable or invalid IRQ")
        fields.update(subtype=sub, mode=mode, vin=vin, pull=pull, input_ctl=in_ctl, source=src,
                      output_ctl=out, enable_ctl=en, irq=irq, irq_owner=owner,
                      irq_enabled=int(m[13], 16), latched=int(m[14], 16))
        if sub in (0x10, 0x11):
            fields.update(direction=mode & 3, function=src & 15)
        elif sub in (1, 5, 9, 13):
            fields.update(direction=(mode >> 4) & 7, function=(mode >> 1) & 7)


def adc_acquisition(data, prefix, count, version, pads):
    """Require a single contiguous sequence of ADC records, including cleanup."""
    last_pad = data.index(prefix + b"pad=4 ")
    skipped = counters(data, prefix + b"sample skipped profile=", rb"0")
    window = counters(data, b"T733 thermal: gpio2 ",
                      rb"checked=([01]) attempted=([01]) isolated=([01]) rc=(-?\d+) restore=(-?\d+)")
    if len(window) != int(version >= 54 and not skipped):
        raise ValueError("unexpected charger pin window")
    if skipped:
        if count != 6 or len(skipped) != 1 or skipped[0].start() < last_pad:
            raise ValueError("ambiguous ADC7 profile rejection")
        return dict(state="profile_mismatch")
    irq = counters(data, prefix + b"irq ",
                   rb"rc=(-?\d+) stable=([01]) rt=([a-f0-9]{1,2}) edge=([a-f0-9]{1,2}) "
                   rb"high=([a-f0-9]{1,2}) low=([a-f0-9]{1,2}) enable=([a-f0-9]{1,2}) "
                   rb"latch=([a-f0-9]{1,2}) access=([a-f0-9]{1,8}) pending=([a-f0-9]{1,8})")
    batch = counters(data, prefix + b"batch ",
                     rb"rc=(-?\d+) step=([0-9]) shots=(\d+) edges=(\d+) irq=([01]) touched=([01]) "
                     rb"restore=(-?\d+) battery=(\d+) charger=(\d+)")
    inputs = counters(data, prefix + b"input=",
                      rb"(14[ab]) samples=5 quality=([0-3]) uv=(\d+) decic=(-?\d+)")
    if (len(irq) != 1 or len(batch) != 1 or not last_pad < irq[0].start() < batch[0].start()
            or count != 7 + len(inputs)):
        raise ValueError("missing or disordered ADC7 acquisition")
    fields = dict(zip(("rt", "edge", "high", "low", "enabled", "latched", "access", "pending"),
                      (int(value, 16) for value in irq[0].groups()[2:])))
    fields.update(rc=int(irq[0][1]), stable=bool(int(irq[0][2])))
    rc, step, shots, edges, registered, touched, restore, battery, charger = map(int, batch[0].groups())
    idle = fields["stable"] and not any(fields[k] for k in ("rc", "enabled", "latched", "access", "pending"))
    if (shots > 10 or max(battery, charger) > 5 or (charger and battery != 5)
            or not battery + charger <= shots <= battery + charger + 1
            or (touched and not idle) or (registered and not touched) or (shots and not registered)
            or (not touched and restore) or (rc == 0) != (step == 9)
            or (not rc and (battery, charger, shots) != (5, 5, 10))):
        raise ValueError("inconsistent ADC7 conversion counters")
    valid = rc == restore == 0 and edges == shots == 10
    pin_status = {}
    if window:
        row = window[0]
        checked, tried, isolated, setup, cleanup = map(int, row.groups())
        if (not irq[0].end() < row.start() < batch[0].start()
                or not isolated <= tried <= checked or (checked and battery != 5)
                or (checked and bool(isolated) == bool(setup)) or (not checked and setup)
                or (not tried and cleanup) or (setup and rc != setup)
                or ((not rc or shots > 5 or charger) and not isolated)):
            raise ValueError("inconsistent GPIO2 acquisition window")
        c = pads["2"].get("controls", {})
        if tried and any(c.get(k) != v for k, v in dict(
                rc=0, subtype=16, mode=0, vin=0, pull=4, input_ctl=0, source=0,
                output_ctl=1, enable_ctl=128, irq=131, irq_owner=0, irq_enabled=0, latched=0).items()):
            raise ValueError("unexpected initial GPIO2 state")
        pin_status["gpio2"] = dict(checked=bool(checked), attempted=bool(tried), isolated=bool(isolated),
                                   rc=setup if checked else None, restore_rc=cleanup if tried else None)
        valid = valid and isolated and not cleanup
    if ([m[1] for m in inputs] != ([b"14b", b"14a"] if valid else [])
            or any(m.start() < batch[0].end() for m in inputs)):
        raise ValueError("unconfirmed ADC7 result")
    values = {}
    for row in inputs:
        channel = "battery" if row[1] == b"14b" else "charger"
        quality, uv, decic = map(int, row.groups()[1:])
        lo, hi = (75073, 978602) if channel == "battery" else (73586, 976459)
        if (quality and (uv or decic)) or (not quality and not (lo <= uv <= hi and -200 <= decic <= 900)):
            raise ValueError("inconsistent ADC7 thermal result")
        values[channel] = dict(quality=quality, microvolts=uv if not quality else None,
                               deci_celsius=decic if not quality else None)
    return dict(irq=fields, rc=rc, step=step, shots=shots, edges=edges, registered=bool(registered),
                restore_rc=restore if touched else None, battery_samples=battery, charger_samples=charger,
                state="completed" if valid else "stopped", readings=values, **pin_status)


def adc7(data, version):
    mode = b"4" if version >= 55 else b"3" if version >= 54 else b"2" if version >= 52 else b"1"
    enabled = option(data, b"t733-adc-info", mode)
    prefix = b"T733 adc7: "
    route = counters(data, prefix + b"route ",
                     rb"rc=(-?\d+) cmd=(-?\d+) irq=(-?\d+) ee=(\d+) owner=(\d+)/(\d+) registered=([01])")
    if not route and prefix not in data:
        return dict(observation="not_observed" if enabled else "not_requested")
    keys = b"T733 keys: PMK8350 PON and PM7325 GPIO6 start=0"
    if not enabled or len(route) != 1 or data[:route[0].start()].count(keys) != 1:
        raise ValueError("unexpected ADC7 route order")
    rc, cmd, irq, ee, owner, irq_owner, registered = map(int, route[0].groups())
    if (not -1 <= cmd < 1024 or not -1 <= irq < 1024 or max(ee, owner, irq_owner) > 255
            or (cmd == -1) != (owner == 255) or (irq == -1) != (irq_owner == 255)):
        raise ValueError("invalid APID metadata")
    report = dict(route_rc=rc, command=cmd, interrupt=irq, ee=ee,
                  write_owner=owner, irq_owner=irq_owner, registered=bool(registered))
    if rc or min(cmd, irq) < 0 or ee or owner or irq_owner or registered:
        if data.count(prefix) != 1:
            raise ValueError("unexpected observation after ADC7 route refusal")
        return dict(report, observation="route_unavailable")
    count = data.count(prefix)
    if count not in ((2, 6, 7, 9) if version >= 52 else (2, 5) if version >= 51 else (2,)):
        raise ValueError("missing or repeated ADC7 result")
    pos = data.find(prefix, route[0].end())
    if pos < 0:
        raise ValueError("ADC7 result outside route window")
    part = data[pos+len(prefix):pos+len(prefix)+240]
    pin = re.match(rb"pin=([234]) rc=(-?\d+) cmd=(-?\d+) owner=(\d+) registered=([01])" + END, part)
    if pin and version == 50:
        return dict(report, observation="pin_unavailable", pin=int(pin[1]), pin_rc=int(pin[2]),
                    pin_command=int(pin[3]), pin_owner=int(pin[4]), pin_registered=bool(int(pin[5])))
    stopped = re.match(rb"observation rc=(-?\d+) status=([a-f0-9]{1,2})/([a-f0-9]{1,2}) stable=0" + END, part)
    if stopped and count == 2:
        # If the first read failed the second status may only be the zeroed
        # buffer. Do not turn either status into a temperature or readiness.
        return dict(report, observation="read_failed_or_changed", rc=int(stopped[1]))
    suffix = rb" stable=1" if version >= 51 else rb" pin_en=([0-7]) stable=1"
    done = re.match(rb"observation rc=0 rev=(\d+)\.(\d+) status=([0-9a-f]{1,2}) sid=(\d+) "
                    rb"dig=([0-9a-f]{1,2}) avg=([0-9a-f]{1,2}) chan=([0-9a-f]{1,2}) "
                    rb"settle=([0-9a-f]{1,2})" + suffix + END, part)
    if (not done or int(done[3], 16) & 0x82 or int(done[4]) > 15 or max(int(done[1]), int(done[2])) > 255):
        raise ValueError("invalid ADC7 observation")
    if version >= 51:
        report["pads"] = adc_pads(data, pos + len(prefix) + done.end(), version)
        if version >= 53:
            pad_controls(data, report["pads"])
        if version >= 52:
            report["acquisition"] = adc_acquisition(data, prefix, count, version, report["pads"])
    else:
        report["pin_en"] = int(done[9])
    return dict(report, observation="stable_registers", revision=[int(done[1]), int(done[2])],
                status=int(done[3], 16), sid=int(done[4]), digital=int(done[5], 16),
                average=int(done[6], 16), channel=int(done[7], 16), settle=int(done[8], 16))


def amplifier(data, version):
    families = counters(data, b"T733 AMP family ",
                        rb"stage=([02]) symbols=([0-3]) present=([0-3]) bytes=(\d+)/(\d+) "
                        rb"instances=(\d+)/(\d+) lookup=([0137]) seen=(\d+)")
    bus = counters(data, b"T733 AMP bus ",
                   rb"sel=([0-7]) scl=([a-f0-9]+) pending=([a-f0-9]+)/([a-f0-9]+) "
                   rb"enable=([a-f0-9]+)/([a-f0-9]+) words=(\d+)/(\d+) marks=(\d+)/(\d+)/(\d+) byte=([0-3])")
    gates = counters(data, b"T733 AMP gates ",
                     rb"rc=(-?\d+) attempted=([01]) released=([01]) restored=([01])")
    controller = counters(data, b"T733 AMP controller ",
                          rb"fw=([a-f0-9]+)/([a-f0-9]+) active=([a-f0-9]+) fifo_off=([01]) dma=([01]) "
                          rb"tx=([a-f0-9]+) rx=([a-f0-9]+) clk=([a-f0-9]+)/([a-f0-9]+) "
                          rb"events=([a-f0-9]) irq=([a-f0-9])")
    pins = counters(data, b"T733 AMP pins ",
                    rb"stage=([012]) mapped=([01]) changed=([0-9a-f]) mux=([0-9a-f]{1,4}) out=([0-9a-f]) "
                    rb"irq=([0-9a-f]) owner=([0-9a-f]) pull=([0-9a-f]{1,2}) drive=([0-9a-f]{1,3}) "
                    rb"valid=([0-9a-f]) high=([0-9a-f]) latch=([0-9a-f])")
    clocks = counters(data, b"T733 AMP clock ",
                      rb"stage=([012]) mapped=([01]) changed=([0-9a-f]+) votes=([0-7]) "
                      rb"master=([0-9a-f]+) slave=([0-9a-f]+) gate=([0-9a-f]+) rcg=([0-9a-f]+) "
                      rb"cfg=([0-9a-f]+) m=([0-9a-f]+) n=([0-9a-f]+) d=([0-9a-f]+)")
    enabled = option(data, b"t733-amp-info", b"3" if version >= 87 else b"2" if version >= 86 else b"1")
    if enabled != (version >= 85) or len(pins) != len(clocks) or (pins and not enabled):
        raise ValueError("amplifier observation does not match boot options")
    result = []
    pos = -1
    for p, c in zip(pins, clocks):
        stage, mapped, changed, mux, out, irq, owner, pull, drive, valid, high, latch = (
            int(v, 16) for v in p.groups())
        index, live, moving, votes, master, slave, gate, rcg, cfg, m, n, divider = (
            int(v, 16) for v in c.groups())
        if (stage != index or stage != len(result) or not pos < p.start() < c.start() or
                (stage == 0 and b"T733 WLAN processor=1" in data[:p.start()]) or
                (stage == 1 and b"T733 WLAN state=2 channels=" not in data[:p.start()]) or
                (stage == 2 and b"T733 ADSP session " not in data[:p.start()])):
            raise ValueError("misordered speaker control observation")
        pos = c.start()
        expected = sum(1 << i for i in (2, 3) if mapped and not (mux >> (4*i) & 15) and
                       not ((irq | owner | changed) & (1 << i)))
        if (valid != expected or (latch | high) & ~valid or latch & ~out or
                (not mapped and any((changed, mux, out, irq, owner, pull, drive))) or
                moving > 1023 or (master | slave) & ~0xf0000002 or gate & ~0xf0000000 or
                rcg & ~0x800000f3 or cfg & ~0x371f or max(m, n, divider) > 65535 or
                (not live and any((moving, votes, master, slave, gate, rcg, cfg, m, n, divider)))):
            raise ValueError("inconsistent speaker control snapshot")
        result.append(dict(stage=stage, pins=dict(mapped=bool(mapped), changed=changed, mux=mux,
            out=out, irq=irq, owner=owner, pull=pull, drive=drive, valid=valid, high=high, latch=latch),
            clock=dict(mapped=bool(live), changed=moving, votes=votes, master=master, slave=slave,
                       gate=gate, command=rcg, cfg=cfg, m=m, n=n, d=divider)))
    summary = dict(enabled=enabled, observations=result)
    observation_stages = [i for i in (0, 2) if i < len(result) and version >= 87]
    if len(families) != len(observation_stages) or len(bus) != (len(controller) if version >= 87 else 0):
        raise ValueError("unexpected IOAudio2 or SE1 detail count")
    for f, index in zip(families, observation_stages):
        stage, symbols, present, device_size, client_size, devices, clients, lookup, seen = map(int, f.groups())
        if (stage != index or f.start() <= clocks[stage].start() or
                (stage + 1 < len(pins) and f.start() >= pins[stage+1].start()) or
                present & ~symbols or bool(present & 1) != bool(device_size) or
                bool(present & 2) != bool(client_size) or (devices and not device_size) or
                (clients and not client_size) or seen > 32 or (seen and not lookup & 2) or
                (seen == 32 and lookup & 4)):
            raise ValueError("inconsistent IOAudio2 observation")
        result[stage]["family"] = dict(symbols=symbols, present=present, device_size=device_size,
            client_size=client_size, devices=devices, clients=clients, lookup=lookup, seen=seen)
    if len(gates) > int(version >= 86) or len(controller) > len(gates):
        raise ValueError("unexpected SE1 report count")
    if not gates:
        return summary
    rc, attempted, released, restored = map(int, gates[0].groups())
    if (len(result) < 2 or gates[0].start() <= clocks[1].start() or
            (len(result) == 3 and gates[0].start() >= pins[2].start()) or
            (not attempted and (not released or restored or not rc)) or
            (restored and not released) or len(controller) != int(not rc and restored)):
        raise ValueError("inconsistent SE1 AP clock observation")
    summary["gate"] = dict(rc=rc, attempted=bool(attempted), released=bool(released),
                           restored=bool(restored))
    if controller:
        fw, other, active, off, dma, tx, rx, mclk, sclk, events, irq = (
            int(v, 16) for v in controller[0].groups())
        if (controller[0].start() <= gates[0].start() or
                (len(result) == 3 and controller[0].start() >= pins[2].start()) or
                max(fw, other) > 65535 or active & ~0x1001 or (tx | rx) & ~0x3fff or
                (mclk | sclk) & ~0xfff1):
            raise ValueError("invalid SE1 register observation")
        summary["controller"] = dict(firmware=fw, secondary=other, i2c=fw >> 8 == 3,
            active=active, fifo_disabled=bool(off), dma=bool(dma), tx=tx, rx=rx,
            clocks=[mclk, sclk], events=events, irq=irq)
        if bus:
            sel, scl, mp, sp, me, se, tw, rw, tm, rm, fm, granule = (
                int(v, 16 if 1 <= i <= 5 else 10) for i, v in enumerate(bus[0].groups()))
            if (bus[0].start() <= controller[0].start() or (len(result) == 3 and bus[0].start() >= pins[2].start()) or
                    fw != 0x303 or other != fw or active or off or dma or scl >= 1 << 30 or
                    max(mp, sp, me, se) >= 1 << 32 or tw >= 1 << 28 or rw >= 1 << 25 or max(tm, rm, fm) > 63):
                raise ValueError("unexpected SE1 bus state")
            summary["bus"] = dict(select=sel, scl=[scl >> 20, (scl >> 10) & 1023, scl & 1023],
                pending=[mp, sp], enable=[me, se], words=[tw, rw], marks=[tm, rm, fm], granule=granule)
    return summary


def summarize(name):
    session = SESSION(name)
    data = session.data
    tags = re.findall(rb"\bt733-build=76b-wpss(\d{2})(?=[\s\0])", data)
    if data.count(b"t733-build=") != 1 or len(tags) != 1 or b"Darwin Kernel Version " in data[1:]:
        raise ValueError("expected one tagged WPSS boot")
    version = int(tags[0])
    meta = adsp(data, version)
    adsp_rails(data, version, meta)
    adsp_requests(data, version, meta)
    adsp_edge(data, version, meta)
    adsp_proxy(data, version, meta)
    adsp_session(data, version, meta)
    adsp_link(data, version, meta)
    adsp_route(data, version, meta)
    adsp_endpoints(data, version, meta)
    adsp_audio(data, version, meta)
    return dict(capture=name, version=version, closed=session.closed, received=len(data),
                i2c=i2c(data), adsp=meta, adc7=adc7(data, version), bluetooth=BLUETOOTH(data),
                amplifier=amplifier(data, version))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("captures", nargs="+", help="basenames in logs/t733-console")
    try:
        print(json.dumps([summarize(name) for name in parser.parse_args().captures], indent=2))
    except (ValueError, OSError, KeyError, TypeError) as exc:
        parser.error(str(exc))

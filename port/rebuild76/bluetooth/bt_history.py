"""Interpret only the T733 secondary board's numeric pin and clock summaries."""
import re

PREFIX = b'T733 BT: '
ROW = re.compile(rb'(?m)^T733 BT: stage=([012]) mapped=([01]) votes=(-[12]|[0-7]) '
                 rb'mux=([0-9a-f]{1,7}) out=([0-9a-f]{1,2}) irq=([0-9a-f]{1,2}) '
                 rb'owner=([0-9a-f]{1,2}) valid=([0-9a-f]{1,2}) high=([0-9a-f]{1,2}) '
                 rb'latch=([0-9a-f]{1,2}) changed=([0-9a-f]{1,2})(?=[\r\n\0])')
LINES = ('cts', 'rts', 'tx', 'rx', 'wl_en', 'bt_en', 'sw_ctrl')
CLOCK = re.compile(rb'(?m)^T733 SE7: stage=([012]) clock=(?:(-[12])|0 '
                   rb'ahb=([a-f0-9]{1,8})/([a-f0-9]{1,8}) branch=([a-f0-9]{1,8}) '
                   rb'cmd=([a-f0-9]{1,8}) cfg=([a-f0-9]{1,4}) m=([a-f0-9]{1,4}) '
                   rb'n=([a-f0-9]{1,4}) d=([a-f0-9]{1,4}))(?=[\r\n\0])')


def clock_status(m):
    """Match a register image to a stock table entry. This is not a measured rate."""
    if m[2]:
        return dict(status="unavailable" if m[2] == b"-1" else "changing")
    a, b, branch, cmd, cfg, numerator, n_reg, d_reg = (int(v, 16) for v in m.groups()[2:])
    if ((a | b) & ~0xf0000002 or branch & ~0xf0000000 or cmd & ~0x800000f3 or cfg & ~0x371f):
        raise ValueError("Invalid SE7 clock field")
    src, hid, mode = (cfg >> 8) & 7, cfg & 31, (cfg >> 12) & 3
    updating = bool(cmd & 0xf1)
    denominator = ((~n_reg) & 0xffff) + numerator
    # gcc-yupik.c:767,909 and clk-rcg2.c:449. Safe-parent settings can
    # remain while a clock is off. Do not infer a UART baud from them.
    nominal = None
    if not updating and mode == 0:
        nominal = {(0, 1): 19200000, (6, 7): 75000000, (1, 11): 100000000}.get((src, hid))
    if not updating and (src, hid, mode) == (6, 1, 2) and (~d_reg & 0xffff) == denominator:
        nominal = {(384, 15625): 7372800, (768, 15625): 14745600, (1536, 15625): 29491200,
                   (8, 75): 32000000, (4, 25): 48000000, (16, 75): 64000000,
                   (4, 15): 80000000, (8, 25): 96000000}.get((numerator, denominator))
    return dict(status="updating" if updating else "stable",
                ahb_status=[a >> 28, b >> 28], ahb_auto=[bool(a & 2), bool(b & 2)],
                branch_off=bool(branch >> 31), branch_fsm=(branch >> 28) & 7,
                root_off=bool(cmd >> 31), root_enabled=bool(cmd & 2),
                parent=src, hid=hid, mode=mode, m=numerator, n_register=n_reg, d_register=d_reg,
                table_hz=nominal)


def decode(m):
    stage, mapped, votes = map(int, m.groups()[:3])
    mux, out, irq, owner, valid, high, latch, changed = (int(v, 16) for v in m.groups()[3:])
    if (max(out, irq, owner, valid, high, latch, changed) > 127 or high & ~valid or
            latch & ~(valid & out) or valid & (0x0f | irq | owner | changed)):
        raise ValueError('Inconsistent Bluetooth control masks')
    if not mapped and any((mux, out, irq, owner, valid, high, latch, changed)):
        raise ValueError('Unmapped pins with nonempty results')
    row = dict(stage=stage, phase=('before_power', 'serving', 'after_release')[stage],
               votes=('changing' if votes == -2 else 'unavailable') if votes < 0 else
                     {name: bool(votes & (1 << i)) for i, name in enumerate(('m_ahb', 's_ahb', 'se7'))},
               mapped=bool(mapped), pins={})
    if not mapped:
        return row
    for i, name in enumerate(LINES):
        bit = 1 << i
        function = (mux >> (4 * i)) & 15
        usable = i >= 4 and not function and not ((changed | irq | owner) & bit)
        if usable != bool(valid & bit):
            raise ValueError('Invalid GPIO control sample')
        pin = dict(changed=bool(changed & bit))
        if not changed & bit:
            pin.update(function=function, output=bool(out & bit),
                       irq_enabled=bool(irq & bit), registered=bool(owner & bit))
        if usable:
            pin['input_high'] = bool(high & bit)
            if out & bit:
                pin['output_latch'] = bool(latch & bit)
        row['pins'][name] = pin
    return row


def engine(data, expected, clocks, rows, detail):
    prefix = b"T733 UART7: "
    gate = list(re.finditer(prefix + rb"gate rc=(-?\d+) attempted=([01]) restored=([01])(?=[\n\r\0])", data))
    config = list(re.finditer(prefix + rb"fw=([0-9a-f]{1,4})/([0-9a-f]{1,4}) active=([0-9a-f]{1,4}) "
                              rb"fifo_off=([01]) dma=([01]) tx=([0-9a-f]{1,4}) rx=([0-9a-f]{1,4}) "
                              rb"clk=([0-9a-f]{1,4})/([0-9a-f]{1,4})(?=[\n\r\0])", data))
    line = list(re.finditer(prefix + rb"loop=([0-3]) tx=([0-3])/(\d+)/(\d+) rx=([048c])/(\d+)/(\d+) "
                            rb"parity=([0-7])/([0-7]) rfr=([0-9a-f]{1,8}) gran=([0-3]) sel=([0-7])(?=[\n\r\0])", data))
    route = list(re.finditer(prefix + rb"gsi=([0-9a-f]) irq=([0-9a-f]) enable=([0-9a-f]{1,8})/([0-9a-f]{1,8}) "
                             rb"pending=([0-9a-f]{1,8})/([0-9a-f]{1,8}) queued=(\d+)/(\d+) "
                             rb"water=(\d+)/(\d+)/(\d+)(?=[\n\r\0])", data))
    active = [i for i, r in enumerate(rows) if r["stage"] == 1]
    if (len(gate) != int(expected and bool(active)) or len(line) != int(detail and bool(config))
            or len(route) != len(line) or len(gate + config + line + route) != data.count(prefix)):
        raise ValueError("Unexpected SE7 gate report")
    if not gate:
        if config:
            raise ValueError("Unmatched SE7 engine report")
        return
    pos = active[0]
    rc, tried, restored = map(int, gate[0].groups())
    if (gate[0].start() < clocks[pos].end() or restored > tried or (not rc and not tried)
            or len(config) != int(not rc and restored)
            or (config and config[0].start() < gate[0].end())
            or (len(clocks) > pos+1 and (config or gate)[0].end() >= clocks[pos+1].start())):
        raise ValueError("Invalid SE7 readback order")
    row = rows[pos]
    if tried:
        pins = row["pins"]
        if (not row["mapped"] or row["votes"] != dict(m_ahb=True, s_ahb=True, se7=False)
                or any(p["changed"] or p["function"] or p["registered"] or p["irq_enabled"] or
                       p["output"] != (k == "wl_en") for k, p in pins.items())
                or not pins["wl_en"]["input_high"] or not pins["wl_en"]["output_latch"]
                or pins["bt_en"]["input_high"] or not pins["sw_ctrl"]["input_high"]):
            raise ValueError("Unexpected SE7 pin state before gate")
    row["engine"] = out = dict(rc=rc, attempted=bool(tried), restored=bool(restored) if tried else None)
    if not config:
        return
    fw, secondary, busy, disabled, dma, tx, rx, mclk, sclk = (int(v, 16) for v in config[0].groups())
    if busy & ~0x1001 or (tx | rx) & ~0x3f3f or (mclk | sclk) & ~0xfff1:
        raise ValueError("Invalid GENI fields")
    out.update(protocol=fw >> 8, uart=(fw >> 8) == 2, revision=fw & 255, secondary=secondary,
               primary_active=bool(busy & 1), secondary_active=bool(busy & 0x1000),
               fifo_disabled=bool(disabled), dma=bool(dma), tx_depth=tx & 63, tx_width=tx >> 8,
               rx_depth=rx & 63, rx_width=rx >> 8, mclk_enabled=bool(mclk & 1),
               sclk_enabled=bool(sclk & 1), mdiv=mclk >> 4, sdiv=sclk >> 4)
    if not detail:
        return
    if (line[0].start() <= config[0].end() or route[0].start() <= line[0].end()
            or (len(clocks) > pos+1 and route[0].end() >= clocks[pos+1].start())
            or (fw, secondary, busy, disabled, dma, tx, rx) != (0x204, 0x204, 0, 0, 0, 0x2010, 0x2020)):
        raise ValueError("Unverified SE7 settings")
    loop, tc, tw, stop, rcfg, rw, stale, tp, rp, rfr, gran, sel = (
        int(x, 16 if i in (4, 9) else 10) for i, x in enumerate(line[0].groups()))
    event, irq, me, se, mi, si, tq, rq, txw, rxw, rfw = (
        int(x, 16 if i < 6 else 10) for i, x in enumerate(route[0].groups()))
    if (max(tw, rw) > 1023 or max(stop, stale) > 0xffffff or rfr & ~0x80000003 or
            tq > 0xfffffff or rq > 0x1ffffff or max(txw, rxw, rfw) > 63):
        raise ValueError("Invalid SE7 control fields")
    out["settings"] = dict(loop=loop, tx_bits=tw, rx_bits=rw, stop_code=stop, cts_masked=bool(tc & 2),
                           tx_parity=bool(tc & 1), rx_parity=bool(rcfg & 8), insert_status=bool(rcfg & 4),
                           stale=stale, parity_config=[tp, rp], rfr=rfr, granularity=gran, selector=sel)
    out["routing"] = dict(gsi=event, irq=irq, enabled=[me, se], pending=[mi, si],
                          queued=[tq, rq], watermarks=[txw, rxw, rfw])


def serial_setup(data, version, rows):
    """Mode 4 reverts the isolated UART before reporting its initial state."""
    prefix = b'T733 SER7: '
    parents = list(re.finditer(prefix + rb'parent=([01])/([01]) l=(\d+) alpha=([a-f0-9]{1,4}) '
                               rb'post=(\d+)(?=[\r\n\0])', data))
    checks = list(re.finditer(prefix + rb'check=(\d+) hw=([01]) cfg=([a-f0-9]{1,4}) '
                              rb'm=([a-f0-9]{1,4}) n=([a-f0-9]{1,4}) d=([a-f0-9]{1,4})(?=[\r\n\0])', data))
    results = list(re.finditer(prefix + rb'rc=(-?\d+) step=([0-5]) changed=([a-f0-9]+)/([a-f0-9]+) '
                               rb'pair=([a-f0-9]+)/([a-f0-9]+) verified=([01]) idle=([01]) '
                               rb'restored=([01]) pins=([01])(?=[\r\n\0])', data))
    selected = [row['engine'] for row in rows if 'engine' in row and row['engine']['rc'] == 0]
    if (len(parents) != int(version >= 61 and bool(selected)) or len(results) != len(parents) or
            len(checks) != int(version >= 62 and bool(selected)) or
            len(parents) + len(results) + len(checks) != data.count(prefix)):
        raise ValueError("Missing or unexpected SE7 line setup")
    if not results:
        return
    p, r = parents[0], results[0]
    following = [data.find(x) for x in (b'T733 UART7: fw=', b'T733 BTVR:', b'T733 BT: stage=2 ')]
    if (not 0 <= data.find(b'T733 UART7: gate rc=0 ') < p.start() < p.end() < r.start() or
            any(0 <= pos < r.end() for pos in following)):
        raise ValueError("Unexpected SE7 programming order")
    voted, locked, l, alpha, post = (int(v, 16 if i == 3 else 10) for i, v in enumerate(p.groups()))
    parent_ok = (voted, locked, l, alpha, post) == (1, 1, 31, 0x4000, 1)
    rc, step, root, line, mclk, sclk, verified, idle, restored, pins = (
        int(v, 16 if 2 <= i <= 5 else 10) for i, v in enumerate(r.groups()))
    if (l > 65535 or post > 15 or root > 15 or line > 511 or (mclk | sclk) & ~0xfff1 or
            rc not in (0, -16, -34, -5, -60, -11) or (rc == -34) != (not parent_ok) or
            (step == 0) != (rc in (-16, -34)) or (not step and restored) or
            (step < 2 and root) or (step < 3 and line) or (step < 4 and (mclk or sclk)) or
            (step >= 3 and root != 15) or bool(verified) != (step == 5) or
            (verified and ((mclk, sclk) != (0x41, 0x41) or line & 0x1f0 != 0x1f0)) or
            (rc == 0) != bool(verified and idle and restored and pins)):
        raise ValueError("Invalid SE7 programming evidence")
    controller = selected[0]
    controller['setup'] = dict(
        parent=dict(voted=bool(voted), locked=bool(locked), l=l, alpha=alpha, even_post=post),
        rc=rc, step=step, root_mask=root, line_mask=line, pair=[mclk, sclk],
        verified=bool(verified), idle=bool(idle), restored=bool(restored) if step else None,
        pins_isolated=bool(pins), gate_restored=controller['restored'],
        nominal_baud=115200 if verified else None, format='8N1' if verified else None,
        hardware_flow_configured=bool(verified), traffic_observed=False)
    if checks:
        c = checks[0]
        check, hw, cfg, m, n, d = (int(s, 16 if i >= 2 else 10) for i, s in enumerate(c.groups()))
        if (not p.end() < c.start() < c.end() < r.start() or check > 18 or
                bool(check) == bool(step) or (check == 1) != (rc == -34) or cfg & ~0x371f or
                (step and any((cfg, m, n, d))) or (1 <= check < 8 and any((hw, cfg, m, n, d)))):
            raise ValueError("Unexpected SE7 setup condition")
        controller['setup']['check'] = check
        controller['setup']['initial_root'] = None if 1 <= check <= 8 else dict(
            hardware_gating=bool(hw), cfg=cfg, m=m, n=n, d=d)


def fifo_transfer(data, version, rows):
    prefix = b'T733 FIFO7: '
    summaries = list(re.finditer(prefix + rb'rc=(-?\d+) step=([0-7]) tx=(\d+) rx=(\d+) words=(\d+) '
                                rb'tail=([0-7]) match=([01]) idle=([01]) restored=([01]) pins=([01])'
                                rb'(?=[\r\n\0])', data))
    events = list(re.finditer(prefix + rb'irq=([a-f0-9]{1,8})/([a-f0-9]{1,8}) cancel=([0-3]) '
                             rb'abort=([0-3]) changes=([a-f0-9]) output=([a-f0-9]{1,2}) '
                             rb'gating=([a-f0-9]{1,3}) select=([a-f0-9]{1,4})(?=[\r\n\0])', data))
    setups = [row['engine']['setup'] for row in rows if row.get('engine', {}).get('setup', {}).get('verified')]
    if (len(summaries) != int(version >= 63 and bool(setups)) or len(events) != len(summaries)
            or data.count(prefix) != len(summaries) + len(events)):
        raise ValueError('Unmatched internal UART transfer')
    if not events:
        return
    r, e = summaries[0], events[0]
    rc, step, sent, received, count, tail, match, idle, restored, isolated = map(int, r.groups())
    master, slave, cancel, abort, changes, output, gating, select = (int(v, 16) for v in e.groups())
    next_records = [data.find(k) for k in (b'T733 UART7: fw=', b'T733 BTVR:', b'T733 BT: stage=2 ')]
    if (not 0 <= data.find(b'T733 SER7: rc=') < r.start() < r.end() < e.start()
            or any(0 <= k <= e.end() for k in next_records) or abort & ~cancel or
            rc not in (0, -5, -6, -11, -16, -60, -84) or max(sent, received) > 5 or
            output > 127 or gating & ~0x37f or
            count > 0x1ffffff or (step < 4 and sent) or (step < 6 and received) or
            (step >= 5 and sent != 5) or (not step and (changes or restored)) or
            (step == 7) != bool(match) or (match and (not master & 1 or
            (count, tail, received) != (2, 1, 5))) or
            (rc == 0) != bool(match and idle and restored and isolated and not abort)):
        raise ValueError('Inconsistent internal UART transfer')
    setups[0]['internal_fifo'] = dict(rc=rc, step=step, sent=sent, received=received,
                                     words=count, tail_bytes=tail, matched=bool(match),
                                     idle=bool(idle), restored=bool(restored) if step else None,
                                     isolated=bool(isolated), irq=[master, slave], cancel=cancel,
                                     abort=abort, changes=changes, output=output, gating=gating,
                                     selector=select)


def supplies(data, expected, clocks):
    pattern = rb"T733 BTPM: rc=([0-6])(?: shared=(\d+)/(\d+)/(\d+) io=([0-9a-f]+)/(\d+) "
    pattern += rb"ipa=([0-9a-f]+)/(\d+) asd=([0-9a-f]+)/(\d+))?(?=[\r\n\0])"
    matches = list(re.finditer(pattern, data))
    if len(matches) != data.count(b"T733 BTPM: ") or len(matches) != int(expected):
        raise ValueError("Unexpected Bluetooth VRM report")
    if not matches:
        return None
    m = matches[0]
    if (not clocks or clocks[0][1] != b"0" or m.start() < clocks[0].end() or
            b"T733 pen: ldoc13 " in data[:m.start()] or (len(clocks) > 1 and m.end() >= clocks[1].start())):
        raise ValueError("Unexpected Bluetooth VRM order")
    rc = int(m[1])
    if bool(rc) == bool(m[2]):
        raise ValueError("Invalid Bluetooth VRM status")
    if rc:
        return dict(rc=rc)
    addresses = [0x40000, 0x40100, 0x40200, *(int(m[i], 16) for i in (5, 7, 9))]
    counts = [int(m[i]) for i in (2, 3, 4, 6, 8, 10)]
    if (len(set(addresses)) != 6 or any((x >> 16) != 4 or x & 15 for x in addresses) or
            any(not 0 < n <= 66 for n in counts) or sum(counts) > 66):
        raise ValueError("Invalid Bluetooth VRM mapping")
    names = ("smpb1", "smpb7", "smpb8", "ldob19", "smpc1", "ldoc11")
    return dict(rc=0, resources={k:dict(address=a, entries=n, wlan=i<3)
                                for i,(k,a,n) in enumerate(zip(names, addresses, counts))})


def requests(data, detail, power, rows):
    prefix = b"T733 BTVR: "
    match = list(re.finditer(prefix + rb"rc=(-?\d+) (?:completed=([0-5]) idle=([01])(?: ref=(?P<ref>[01]))?|"
                             rb"io=(\d+)/([01]) ipa=(\d+)/([01]) asd=(\d+)/([01]))(?=[\r\n\0])", data))
    if len(match) > 1 or len(match) != data.count(prefix):
        raise ValueError("Incomplete Bluetooth VRM request report")
    if not match:
        return
    m = match[0]
    engine = [row for row in rows if row["stage"] == 1 and "engine" in row]
    known = [0x40000, 0x40100, 0x40200, 0x42200, 0x42700, 0x41400]
    if (not detail or len(engine) != 1 or not power or power["rc"] or
            [v["address"] for v in power["resources"].values()] != known or
            [v["entries"] for v in power["resources"].values()] != [2, 2, 2, 1, 1, 1] or
            not 0 <= data.rfind(b"T733 UART7: ") < m.start() or
            b"T733 BT: stage=2 " in data[:m.start()]):
        raise ValueError("Unverified Bluetooth VRM request order")
    rc = int(m[1])
    build = int(re.search(rb'\bt733-build=76b-wpss(\d+)\b', data)[1])
    guarded = build >= 60
    if bool(rc) != bool(m[2]) or (rc and guarded != (m["ref"] is not None)):
        raise ValueError("Invalid VRM request result")
    summary = power["requests"] = dict(rc=rc, completed=int(m[2]) if rc else 6,
                                       idle=m[3] == b"1" if rc else True)
    if guarded:
        summary["xo_checks"] = int(m[2]) + int(m["ref"]) if rc else 6
    if not rc:
        for index, k in enumerate(("ldob19", "smpc1", "ldoc11")):
            mv, en = int(m[5 + 2*index]), int(m[6 + 2*index])
            if not (0 if guarded else 2) <= mv <= 8191:
                raise ValueError("Invalid voltage request")
            summary[k] = dict(mv=mv, enabled=bool(en))


def shared_requests(data, version, power):
    prefix = b'T733 BTREQ: '
    reports = list(re.finditer(prefix + rb'rc=(-?\d+) done=([0-9]) refs=([0-9]) idle=([01]) '
                               rb'flags=([0-9a-f]{1,4}) other=([0-9a-f]{1,4})(?=[\r\n\0])', data))
    values = list(re.finditer(prefix + rb'mode=([0-7])/([0-7])/([0-7]) b1=(\d+)/([01]) '
                              rb'b7=(\d+)/([01]) b8=(\d+)/([01])(?=[\r\n\0])', data))
    first = (power or {}).get('requests')
    expected = version >= 62 and first and first['rc'] == 0
    if (len(reports) != int(bool(expected)) or len(values) > len(reports) or
            len(reports) + len(values) != data.count(prefix)):
        raise ValueError('Unexpected shared supply telemetry')
    if not reports:
        return
    r = reports[0]
    rc, done, refs, idle, flags, extra = (int(x, 16 if i >= 4 else 10)
                                         for i, x in enumerate(r.groups()))
    boundary = data.find(b'T733 BT: stage=2 ')
    if (not 0 <= data.find(b'T733 BTVR: rc=0 ') < r.start() or
            (boundary >= 0 and boundary <= (values or reports)[0].end()) or
            bool(values) != (rc == 0) or not done <= refs <= done + 1 or
            (flags | extra) >> (done + 6) or (rc == 0 and (done != 9 or extra)) or
            (rc == -6 and (done or refs)) or (rc == -33 and not extra)):
        raise ValueError('Inconsistent supply transaction counts')
    if refs and data[:r.start()].count(b'T733 pen: rail active=1 mv=3300 en=1 mode=7') != 1:
        raise ValueError('No active same-boot pen reference')
    summary = power['additional_requests'] = dict(rc=rc, completed=done, pen_checks=refs,
                                                 idle=bool(idle), bit31=flags, outside_mask=extra)
    if not rc:
        if values[0].start() <= r.end():
            raise ValueError('Unexpected shared supply order')
        io, asd, b8, *pairs = map(int, values[0].groups())
        summary['mode'] = dict(ldob19=io, ldoc11=asd, smpb8=b8)
        for i, k in enumerate(('smpb1', 'smpb7', 'smpb8')):
            mv, enabled = pairs[2*i:2*i+2]
            if not 0 <= mv <= 8191:
                raise ValueError('Invalid shared voltage field')
            summary[k] = dict(mv=mv, enabled=bool(enabled))


def zero_requests(power):
    base = power["requests"]
    more = power.get('additional_requests')
    return (not base['rc'] and more and not more['rc'] and more['idle'] and
                   not (more['bit31'] or more['outside_mask'] or any(more['mode'].values())) and
                   all(not item['mv'] and not item['enabled'] for group, names in
                       ((base, ('ldob19', 'smpc1', 'ldoc11')), (more, ('smpb1', 'smpb7', 'smpb8')))
                       for item in (group[k] for k in names)))


def io_request(data, version, power, rows):
    """Separate the write acknowledgement, fresh readback and pad release."""
    prefix = b'T733 BTIO: '
    state = list(re.finditer(prefix + rb'rc=(-?\d+) step=([0-5]) serial=([01]) baseline=([01]) '
                             rb'low=([01]) on=([01]) undo=(-?\d+) failed=([0-3]) released=([01]) '
                             rb'idle=([01]) pins=([01])(?=[\r\n\0])', data))
    masks = list(re.finditer(prefix + rb'touched=([0-7]) confirmed=([0-7]) dropped=([0-7]) '
                             rb'tagged=([a-f0-9]{1,2}) writes=([0-6]) checks=([0-6]) '
                             rb'same=([a-f0-9]{1,2}) nonzero=([a-f0-9]{1,2})(?=[\r\n\0])', data))
    base = (power or {}).get('requests')
    expected = version == 64 and base is not None
    if len(state) != int(expected) or len(masks) != len(state) or data.count(prefix) != 2 * len(state):
        raise ValueError('Incomplete L19B sequence')
    if not state:
        return
    s, m = state[0], masks[0]
    before = max(data.rfind(key) for key in (b'T733 BTVR: ', b'T733 BTREQ: '))
    after = data.find(b'T733 BT: stage=2 ')
    if not 0 <= before < s.start() < s.end() < m.start() or (after >= 0 and after <= m.end()):
        raise ValueError('Invalid L19B sequence order')
    rc, step, serial, baseline, low, on, undo, failed, released, idle, pins = map(int, s.groups())
    touched, confirmed, dropped, tagged, writes, checks, same, nonzero = (int(v, 16) for v in m.groups())
    supplies_ok = zero_requests(power)
    setup = next((r['engine']['setup'] for r in rows if 'setup' in r.get('engine', {})), {})
    loop = setup.get('internal_fifo', {})
    valid = {0, -5, -6, -11, -16, -17, -22, -34, -35, -60, -84}
    # Acquisition is a prefix. Removal is a suffix of the attempted fields.
    attempted = touched.bit_count()
    removed = dropped.bit_count()
    acknowledged = touched | (dropped << 3)
    if failed:
        acknowledged |= 1 << (failed + 2)
    if (rc not in valid or undo not in valid or bool(undo) != bool(failed) or
            (serial and (loop.get('rc') != 0 or setup['rc'] or not setup['gate_restored'])) or
            (baseline and not supplies_ok) or bool(step) != bool(serial and baseline) or
            (not step and rc != -6) or bool(low) != (step >= 2) or
            touched != (1 << attempted) - 1 or attempted > max(0, step-1) or
            confirmed not in (touched, touched >> 1) or dropped & ~touched or
            (touched ^ dropped) != (1 << (attempted - removed)) - 1 or
            (failed and not touched & (1 << (failed - 1))) or
            (touched != dropped and (released or not undo)) or
            (step == 5 and confirmed != 7) or (on and step != 5) or
            not attempted + removed <= writes <= acknowledged.bit_count() or
            not confirmed.bit_count() + removed <= checks <= writes or
            (tagged | nonzero) & ~acknowledged or same & ~nonzero or
            max(tagged.bit_count(), nonzero.bit_count()) > writes or tagged.bit_count() > checks or
            (rc == 0) != bool(on and not undo and released and idle and pins and
                              touched == confirmed == dropped == 7 and checks == writes == 6)):
        raise ValueError('Inconsistent L19B readback or cleanup')
    power['ldob19_cycle'] = dict(rc=rc, step=step, serial=bool(serial), zero_baseline=bool(baseline),
        reset_low=bool(low), request_active=bool(on), undo=undo, failed=failed, released=bool(released),
        idle=bool(idle), pins_isolated=bool(pins), touched=touched, confirmed=confirmed, dropped=dropped,
        read_bit31=tagged, writes=writes, checks=checks, same_ack=same, nonzero_ack=nonzero,
        physical_voltage_verified=False)


def version_request(data, version, power, rows):
    """Check the sequence and field masks before accepting a hardware version."""
    supply, hci = b'T733 BTPWR: ', b'T733 HCI: '
    if version < 65 or not (power or {}).get('requests'):
        if supply in data or hci in data:
            raise ValueError('Unexpected external probe')
        return None
    if (version >= 68 and supply not in data and hci not in data and
            [r['stage'] for r in rows] == [0, 1] and b'T733 WLAN return_ready=' not in data):
        # A live capture can stop during either idle interval. No
        # identification or release is inferred without the final rows.
        return dict(pending=True)

    def one(prefix, pattern, hex_positions=()):
        # A different CPU may have left an unterminated printk fragment
        # immediately before the prefix. Require the entire numeric record,
        # its terminator, exact prefix count and relative order.
        records = list(re.finditer(prefix + pattern + rb'(?=[\r\n\0])', data))
        if len(records) != 1:
            raise ValueError('Missing or repeated Bluetooth record')
        record, = records
        return record.start(), tuple(int(v, 16 if i in hex_positions else 10)
                                     for i, v in enumerate(record.groups()))

    state, flags = one(supply, rb'rc=(-?\d+) step=(\d+) serial=([01]) baseline=([01]) low=([01]) '
                       rb'on=([01]) high=([01]) tried=([01]) down=([01])')
    masks, values = one(supply, rb'touched=([a-f0-9]{1,2}) confirmed=([a-f0-9]{1,2}) '
                        rb'dropped=([a-f0-9]{1,2}) tagged=([a-f0-9]{1,4}) writes=(\d+) checks=(\d+) '
                        rb'same=([a-f0-9]{1,4}) nonzero=([a-f0-9]{1,4})', (0, 1, 2, 3, 6, 7))
    end, release = one(supply, rb'undo=(-?\d+) failed=([a-f0-9]{1,2}) port=([01]) released=([01]) '
                       rb'idle=([01]) pins=([01]) safe=([01])', (1,))
    rc, step, serial, baseline, low, on, high, tried, down = flags
    touched, confirmed, dropped, tagged, writes, checks, same, nonzero = values
    undo, failed, port, released, idle, pins, safe = release
    before = max(data.rfind(k) for k in (b'T733 BTVR: ', b'T733 BTREQ: '))
    after = data.find(b'T733 BT: stage=2 ')
    setup = next((r['engine']['setup'] for r in rows if 'setup' in r.get('engine', {})), {})
    loop = setup.get('internal_fifo', {})
    attempted = touched.bit_count()
    removed = dropped.bit_count()
    possible = touched | ((dropped | failed) << 8)
    valid = {0, -5, -6, -11, -16, -17, -22, -34, -35, -60, -84}
    if (not 0 <= before < state < masks < end or data.count(supply) != 3 or
            (after >= 0 and after <= end) or rc not in valid or undo not in valid or
            (baseline and not zero_requests(power)) or
            (serial and (loop.get('rc') != 0 or setup['rc'] or not setup['gate_restored'])) or
            bool(step) != bool(serial and baseline) or step > 13 or (not step and rc != -6) or
            bool(low) != (step >= 2) or bool(on) != (step >= 11) or
            bool(high) != bool(tried) or bool(tried) != (step == 13) or (down and not on) or
            touched != (1 << attempted) - 1 or attempted > max(0, step - 1) or
            confirmed not in (touched, touched >> 1) or confirmed & ~tagged or
            (step >= 10 and confirmed != 255) or bool(failed) != bool(undo) or
            (dropped | failed) & ~touched or (released and dropped != touched) or
            (touched != dropped and not undo) or not attempted + removed <= writes <= possible.bit_count() or
            not confirmed.bit_count() + removed <= checks <= writes or tagged.bit_count() > checks or
            nonzero.bit_count() > writes or (tagged | nonzero) & ~possible or same & ~nonzero or
            bool(safe) != bool(port and released and idle) or
            (not rc and not (tried and down and safe and pins and not undo and
                             touched == confirmed == dropped == 255 and writes == checks == 16))):
        raise ValueError('Inconsistent Bluetooth supply sequence')
    for group in (7, 0x38, 0xc0):
        missing = (touched ^ dropped) & group
        if missing:
            stop_bit = 1 << (missing.bit_length() - 1)
            if not failed & stop_bit or missing != (touched & group & (2 * stop_bit - 1)):
                raise ValueError('Invalid supply withdrawal order')
    ctrl = dict(rc=rc, step=step, serial=bool(serial), zero_baseline=bool(baseline),
                low=bool(low), on=bool(on), high=bool(high), tried=bool(tried), down=bool(down),
                touched=touched, confirmed=confirmed, dropped=dropped, tagged=tagged,
                writes=writes, checks=checks, same_ack=same, nonzero_ack=nonzero,
                undo=undo, failed=failed, port_released=bool(port), released=bool(released),
                idle=bool(idle), isolated=bool(pins), safe=bool(safe), physical_voltage_verified=False)
    if not tried:
        if hci in data or (serial and not port):
            raise ValueError('UART transaction without BT_EN')
        return ctrl

    first, control = one(hci, rb'rc=(-?\d+) check=(\d+) setup=([01]) start=([01]) step=([0-7]) '
                         rb'cts=([01]) tx=(\d+) rx=(\d+) parse=([0-9])')
    second, stats = one(hci, rb'groups=(\d+) words=(\d+) discard=(\d+) irq=([a-f0-9]{1,8})/'
                        rb'([a-f0-9]{1,8}) cancel=([0-3]) abort=([0-3])', (3, 4))
    third, stop = one(hci, rb'detached=([01]) restored=([01]) empty=([01]) clock=([01]) gate=([01])')
    err, check, verified, started, stage, cts, tx, rx, parse = control
    groups, words, discard, master, slave, cancel, abort = stats
    detached, restored, empty, clock, gate = stop
    if (not before < first < second < third < state or data.count(hci) != 3 + int(not err) or
            err not in (0, -5, -6, -11, -12, -16, -60, -84) or check > 18 or
            (verified and check) or (started and not verified) or bool(stage) != bool(started) or
            abort & ~cancel or (cts and stage < 4) or (stage >= 5 and not cts) or
            (stage < 5 and tx) or (stage < 6 and (groups or words or rx or parse)) or
            (stage >= 6 and tx != 5) or tx not in (0, 4, 5) or rx > 21 or
            not 0 <= groups <= 21 or not 0 <= words <= 32 or discard > 32 or rx > words * 4 or
            (stage == 7 and (rx != 21 or parse or not master & 1)) or
            (started and port != int(all(stop))) or
            (not err and not (stage == 7 and port and all(stop) and groups and not discard and not abort))):
        raise ValueError('Invalid HCI transaction or release')
    event = ctrl['hci'] = dict(rc=err, check=check, setup=bool(verified), started=bool(started), step=stage,
        cts=bool(cts), sent=tx, received=rx, parse=parse, groups=groups, words=words, discard=discard,
        irq=[master, slave], cancel=cancel, abort=abort, detached=bool(detached), restored=bool(restored),
        empty=bool(empty), clock_restored=bool(clock), gate_restored=bool(gate))
    if not err:
        last, info = one(hci, rb'product=([a-f0-9]{1,8}) patch=([a-f0-9]{1,4}) '
                         rb'rom=([a-f0-9]{1,4}) soc=([a-f0-9]{1,8})', range(4))
        if not third < last < state or not info[2] or not info[3]:
            raise ValueError('Incomplete controller version')
        event['version'] = dict(zip(('product', 'patch', 'rom', 'soc'), info))
    return ctrl


def capabilities(data, version, controller):
    """Count only matched completions. WPSS67 adds one gated local reset."""
    prefix = b'T733 BTCAP: '
    vendor = (controller or {}).get('hci', {})
    if version < 66 or vendor.get('step') != 7:
        if prefix in data:
            raise ValueError('Capabilities without version transaction')
        return
    start = data.rfind(b'T733 HCI: ')
    end = data.find(b'T733 BTPWR: ')
    last = start
    lines = 0

    def take(pattern, hex_fields=()):
        nonlocal last, lines
        rows = list(re.finditer(prefix + pattern + rb'(?=[\r\n\0])', data))
        if len(rows) != 1 or not 0 <= last < rows[0].start() < rows[0].end() < end:
            raise ValueError('Missing, repeated or reordered HCI capability record')
        last = rows[0].end()
        lines += 1
        return tuple(int(v, 16 if j in hex_fields else 10) for j, v in enumerate(rows[0].groups()))

    rc, step, op, sent, done, skipped, available = take(
        rb'rc=(-?\d+) step=([0-9]|1[0-7]) op=([a-f0-9]{1,4}) sent=([a-f0-9]{1,5}) done=([a-f0-9]{1,5}) '
        rb'skipped=([a-f0-9]{1,5}) available=([a-f0-9]{1,5})', range(2, 7))
    received, groups, words, kind, credit, status, parse = take(
        rb'rx=(\d+) groups=(\d+) words=(\d+) event=([a-f0-9]{1,2}) credit=(\d+) '
        rb'status=(\d+) parse=([0-6])', (3,))
    ops = (0x1001, 0x1002, 0x1003, 0x1005, 0x2002, 0x2003, 0x201c, 0x202f)
    lengths = (15, 71, 15, 14, 10, 15, 15, 15)
    if version >= 67:
        ops += (0x0c03, 0x0c19, 0x0c66, 0x0c6c)
        lengths += (7, 8, 8, 9)
    if version >= 69:
        ops += (0x1004, 0x1004, 0x1004, 0x0c55, 0x0c79)
        lengths += (17, 17, 17, 8, 8)
    full = (1 << len(ops)) - 1
    if step > len(ops) or max(sent, done, skipped, available) > full:
        raise ValueError('Unexpected command for this version')
    minimum = sum(n for i, n in enumerate(lengths) if done & (1 << i))
    pending = sent ^ done
    mask = 1 << (step - 1) if step else 0
    prefix_mask = mask - 1 if mask else 0
    if (rc not in (0, -5, -6, -11, -16, -22, -34, -60, -84) or
            op != (ops[step - 1] if step else 0) or
            (not step and rc not in (-16, -34)) or sent & skipped or skipped & 3 or done & ~sent or
            pending not in (0, mask) or (available and not done & 2) or
            sent & ~(available | 3) or (rc and (done | skipped) != prefix_mask) or
            (not rc and (not mask or (sent | skipped) != full or pending or
                         sent.bit_length() != step or not done & 2 or kind != 14 or status or parse)) or
            not minimum <= received <= minimum + (71 if pending else 0) or
            not done.bit_count() <= groups <= 32 * sent.bit_count() or
            not groups - int(bool(pending)) <= words <= 32 * sent.bit_count() or received > 4 * words or
            kind not in (0, 14, 15) or max(credit, status) > 255 or (status and not pending) or
            (parse and (kind or not pending)) or
            (rc == -6 and (not pending or not kind or (kind == 14 and not status)))):
        raise ValueError('Inconsistent HCI command accounting')
    cap = controller['capabilities'] = dict(rc=rc, step=step, opcode=op,
        sent=sent, done=done, skipped=skipped, available=available, received=received,
        groups=groups, words=words, event=kind, credit=credit, status=status, parse=parse)
    if done & 1:
        spec, rev, lmp, company, sub = take(rb'hci=(\d+) rev=([a-f0-9]{1,4}) lmp=(\d+) '
                                            rb'company=(\d+) subver=([a-f0-9]{1,4})', (1, 4))
        if max(spec, lmp) > 255 or company > 65535:
            raise ValueError('Invalid HCI version range')
        cap['version'] = dict(hci=spec, revision=rev, lmp=lmp, company=company, subversion=sub)
    bredr = le = dle = ssp = 0
    scan = host = simultaneous = 0
    if done & 2:
        n, flags, bredr, le, ssp = take(rb'commands=(\d+) features=(\d+) bredr=([01]) le=([01]) ssp=([01])')
        if not available.bit_count() <= n <= 512 or flags > 64 or (not done & 4 and (flags or bredr or le or ssp)):
            raise ValueError('Invalid local features or command count')
        cap.update(command_count=n, feature_count=flags, bredr=bool(bredr), le=bool(le), ssp=bool(ssp))
    if done & 0x18:
        sizes = take(rb'acl=(\d+)/(\d+) sco=(\d+)/(\d+) le=(\d+)/(\d+)')
        if (max(sizes) > 65535 or max(sizes[2], sizes[5]) > 255 or
                (not done & 8 and any(sizes[:4])) or (not done & 16 and any(sizes[4:]))):
            raise ValueError('Invalid buffer sizes')
        cap['buffers'] = {k: dict(bytes=sizes[i], count=sizes[i+1])
                          for i, k in ((0, 'acl'), (2, 'sco'), (4, 'le')) if done & (16 if i == 4 else 8)}
    if done & 0x60:
        flags, dle, phy2, coded, ext, states = take(
            rb'le_features=(\d+) dle=([01]) phy2=([01]) coded=([01]) extadv=([01]) states=(\d+)')
        if (max(flags, states) > 64 or flags < dle + phy2 + coded + ext or
                (not done & 32 and flags) or (not done & 64 and states)):
            raise ValueError('Invalid LE features')
        if done & 32:
            cap['le_features'] = dict(count=flags, dle=bool(dle), phy2=bool(phy2),
                                      coded=bool(coded), extended_advertising=bool(ext))
        if done & 64:
            cap['le_states'] = states
    if done & 128:
        size = take(rb'tx=(\d+)/(\d+) rx=(\d+)/(\d+)')
        if max(size) > 65535:
            raise ValueError('Invalid LE data length')
        cap['le_max'] = dict(zip(('tx_bytes', 'tx_us', 'rx_bytes', 'rx_us'), size))
    allowed = 3 | (available & 4) | (available & 8 if bredr else 0)
    if le:
        allowed |= available & (0xf0 if dle else 0x70)
    if version >= 67 and (done & 255) == 255:
        v = cap['version']
        if ((available & 255) == 0xfd and v['company'] == 29 and v['hci'] == v['lmp'] == 11
                and v['subversion'] == 0x24c7):
            allowed |= available & 0x100
    if done & 0x100:
        reset, scan, flow, host, simultaneous = take(
            rb'reset=([01]) scan=(\d+) flow=(\d+) lehost=(\d+) simultaneous=(\d+)')
        if (not reset or scan > 3 or max(flow, host, simultaneous) > 1 or
                (scan and not done & 0x200) or (flow and not done & 0x400) or
                ((host or simultaneous) and not done & 0x800)):
            raise ValueError('Invalid HCI controller state')
        allowed |= available & (0x200 if scan else 0xe00)
        setup = cap['startup'] = dict(reset_complete=True)
        if done & 0x200:
            setup['scan_enable'] = scan
        if done & 0x400:
            setup['flow_control_mode'] = flow
        if done & 0x800:
            setup.update(le_host_supported=bool(host), simultaneous=bool(simultaneous))
    if version >= 69:
        tx, ext, pages, maximum, flags, secure, pair, sc = take(
            rb'txbytes=(\d+) extended=([01]) pages=([0-7]) max=(\d+) flags=([a-f0-9]) '
            rb'secure=([01]) pairing=([01]) hostsecure=([01])', (4,))
        expected = sent.bit_count() * 4 + (sent & 0x7000).bit_count()
        partial = int(bool(rc == -5 and pending & 0x7000))
        if (not expected - partial <= tx <= expected or (ext and not done & 4) or
                available & 0x7000 not in (0, 0x7000) or pages != ((done >> 12) & 7) or
                pages not in (0, 1, 3, 7) or not pages.bit_length()-1 <= maximum <= 255 or
                (maximum and not pages) or (flags and not pages & 2) or (secure and not pages & 4) or
                (pages & 2 and ((flags >> 1) & 3) != host | (simultaneous << 1)) or
                pair != (flags & 1 if done & 0x8000 else 0) or
                sc != (flags >> 3 if done & 0x10000 else 0)):
            raise ValueError('Invalid feature page or host support cross-check')
        if ext and bredr and not scan and (done & 0xbff) == 0xbff:
            allowed |= available & 0x1000
            if pages & 1 and maximum >= 1:
                allowed |= available & 0x2000
            if pages & 2:
                if maximum >= 2:
                    allowed |= available & 0x4000
                if ssp:
                    allowed |= available & 0x8000
            if pages & 4 and secure:
                allowed |= available & 0x10000
        cap['sent_bytes'] = tx
        extended = cap['extended'] = dict(advertised=bool(ext), pages=pages)
        if pages:
            extended['max_page'] = maximum
        if pages & 2:
            extended['host_flags'] = flags
        if pages & 4:
            extended['secure_controller'] = bool(secure)
        if done & 0x8000:
            extended['simple_pairing_mode'] = bool(pair)
        if done & 0x10000:
            extended['secure_host_support'] = bool(sc)
    if (data.count(prefix) != lines or sent & ~allowed or skipped & allowed or
            (rc and mask and not mask & allowed)):
        raise ValueError('Unadvertised capability read or unexpected record')


def polling(data, version, controller):
    """Correlate the service-loop timing with commands actually submitted."""
    prefix = b'T733 BTPOLL: '
    hci = (controller or {}).get('hci', {})
    if version < 68 or not hci.get('started'):
        if prefix in data:
            raise ValueError('Unexpected service loop report')
        return
    records = list(re.finditer(prefix + rb'polls=(\d+) idle=(\d+) rxwait=(\d+) ctswait=(\d+) '
        rb'maxgap=(\d+) elapsed=(\d+) paused=([a-f0-9]{1,3}) scan=(\d+) host=(\d+) '
        rb'stop=([01])(?=[\r\n\0])', data))
    if len(records) != 1 or data.count(prefix) != 1:
        raise ValueError('Missing or repeated service loop report')
    row, = records
    start = max(data.rfind(b'T733 HCI: '), data.rfind(b'T733 BTCAP: '))
    if not 0 <= start < row.start() < row.end() < data.find(b'T733 BTPWR: '):
        raise ValueError('Out-of-order service loop report')
    polls, idle, rx, cts, gap, elapsed, mask, scan, host, stop = (
        int(v, 16 if i == 6 else 10) for i, v in enumerate(row.groups()))
    cap = controller.get('capabilities', {})
    sent, done = cap.get('sent', 0), cap.get('done', 0)
    progress = (int(hci['sent'] == 5) + int(hci['step'] == 7) +
                sent.bit_count() + done.bit_count())
    if (polls < idle + rx + cts + progress + stop or elapsed < scan + host or gap > elapsed or
            mask != sent & 0xa00 or max(polls, elapsed) > 0xffffffff or
            (stop and controller['rc'] != -11) or
            (not hci['rc'] and not cap.get('rc') and (stop or elapsed > 6000))):
        raise ValueError('Inconsistent HCI polling counters')
    for bit, delay in ((0x200, scan), (0x800, host)):
        if not (1000 <= delay <= 1150 if mask & bit else delay == 0):
            raise ValueError('Invalid HCI idle interval')
    controller['service'] = dict(polls=polls, idle=idle, rx_waits=rx, cts_waits=cts,
        max_gap_ms=gap, elapsed_ms=elapsed, delayed_commands=mask, scan_delay_ms=scan,
        host_delay_ms=host, stopped=bool(stop))


def inspect(data, *, draining=False):
    """The authenticated return capture is separate and has no boot arguments."""
    matches = list(ROW.finditer(data))
    clocks = list(CLOCK.finditer(data))
    current = re.findall(rb'\bt733-build=76b-wpss(\d+)\b', data)
    expected = bool(current and int(current[0]) >= 53)
    if (len(clocks) != data.count(b'T733 SE7: ') or (expected or clocks) and len(matches) != len(clocks)
            or (not draining and clocks and not expected)):
        raise ValueError("Missing or ambiguous SE7 clock snapshot")
    if data.count(PREFIX) != len(matches):
        raise ValueError('Unrecognized Bluetooth observer record')
    args = re.findall(rb'\bt733-bt-info=([^\s\0]+)', data)
    probe = bool(current and int(current[0]) >= 56)
    detail = bool(current and int(current[0]) >= 58)
    setup = bool(current and int(current[0]) >= 61)
    version = int(current[0]) if current else 0
    mode = (b'11' if version >= 69 else b'10' if version >= 68 else b'9' if version >= 67 else
            b'8' if version >= 66 else b'7' if version >= 65 else
            b'6' if version >= 64 else b'5' if version >= 63 else
            b'4' if setup else b'3' if detail else b'2' if probe else b'1')
    if data.count(b't733-bt-info=') != len(args) or args not in ([], [mode]) or (draining and args):
        raise ValueError('Unexpected Bluetooth observer argument')
    if not matches:
        if any(k in data for k in (b"T733 UART7: ", b"T733 BTPM: ", b"T733 BTVR: ",
                                    b"T733 SER7: ", b"T733 BTREQ: ", b"T733 FIFO7: ", b"T733 BTIO: ",
                                    b"T733 HCI: ", b"T733 BTPWR: ", b"T733 BTCAP: ", b"T733 BTPOLL: ")):
            raise ValueError("SE7 records without a pin snapshot")
        return dict(observation='not_observed' if draining or args else 'not_requested')
    rows = [decode(m) for m in matches]
    for i, record in enumerate(clocks):
        if (record[1] != matches[i][1] or record.start() < matches[i].end()
                or (i + 1 < len(matches) and record.end() > matches[i+1].start())
                or (not record[2] and not isinstance(rows[i]["votes"], dict))):
            raise ValueError("Unexpected SE7 clock order or missing vote")
        rows[i]["clock"] = clock_status(record)
    stages = [row['stage'] for row in rows]
    engine(data, probe, clocks, rows, detail)
    serial_setup(data, int(current[0]) if current else 0, rows)
    fifo_transfer(data, int(current[0]) if current else 0, rows)
    power = supplies(data, probe, clocks)
    requests(data, detail, power, rows)
    shared_requests(data, version, power)
    io_request(data, version, power, rows)
    controller = version_request(data, version, power, rows)
    capabilities(data, version, controller)
    polling(data, version, controller)
    if ((draining and stages != [2]) or (not draining and
            (not args or stages not in ([0], [0, 1], [0, 2], [0, 1, 2])))):
        raise ValueError('Unexpected Bluetooth observer stages')
    for m, stage in zip(matches, stages):
        before, after = data[:m.start()], data[m.end():]
        if stage == 0 and any(k in before for k in (b'T733 WLAN processor=1', b'T733 pen: ldoc13 ')):
            raise ValueError('Late initial pin sample')
        if stage == 1 and len(re.findall(rb'(?m)^T733 WLAN state=2 channels=[1-9]\d* '
                                        rb'stations=\d+ error=0(?=[\r\n\0])', before)) != 1:
            raise ValueError('No serving transition before pin sample')
        if stage == 2 and (before.count(b'T733 WLAN PAS op=6 transport=0 rc=0') != 1 or
                           after.count(b'T733 WLAN return_ready=1') != 1):
            raise ValueError('No matching WLAN release around pin sample')
    result = dict(observation='metadata_only', snapshots=rows, hci_transport_verified=False)
    if any(r.get('engine', {}).get('setup', {}).get('step') for r in rows):
        result['observation'] = 'isolated_uart_configuration'
    if power is not None:
        result["vrm"] = power
        if power.get('ldob19_cycle', {}).get('touched'):
            result['observation'] = 'ldob19_reset_low'
    if controller:
        result['controller'] = controller
        if controller.get('pending'):
            result['observation'] = 'awaiting_controller_release'
            return result
        result['observation'] = 'external_version_attempt' if controller['tried'] else 'supply_sequence'
        if controller.get('hci', {}).get('version') and not controller['rc'] and controller['safe']:
            result['observation'] = 'external_version_confirmed'
            result['hci_transport_verified'] = True
            cap = controller.get('capabilities', {})
            if (cap.get('done', 0) & 255) == 255 and not cap.get('rc'):
                result['observation'] = 'standard_capabilities_confirmed'
                if cap.get('startup', {}).get('scan_enable') == 0:
                    result['observation'] = 'controller_reset_scan_disabled'
                    if (controller.get('service', {}).get('delayed_commands') == 0xa00
                            and cap['done'] & 0xa00 == 0xa00):
                        result['observation'] = 'controller_post_idle_confirmed'
    return result

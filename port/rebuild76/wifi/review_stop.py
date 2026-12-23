"""Offline postmortem only. A completed cleanup never authorizes a retry."""
from pathlib import Path
import re
import sys

import cycle
import report30
from radio_versions import RADIO

END = re.compile(rb'pas_init=1 started=1 safe=([01]) runner=(-?[0-9]{1,10})')
FLAGS = re.compile(rb'drain=([01]) pas=([01]) rails=([01]) off=([01]) detach=([01]) clean=0')
SCM = re.compile(rb'SCM op=6 resumes=([0-9]{1,4}) busy_retries=([0-9]{1,2}) pending=([01])')
PAS = re.compile(rb'PAS op=6 transport=(-?[0-9]{1,10}) rc=(unknown|-?[0-9]{1,10})')
STEPS = ('none','htc','htt','wmi','htc-start','service','reo','init','unified','version','mac','hif')


def require(condition):
    if not condition:
        raise ValueError('Missing, mixed or inconsistent stop evidence')


def inactive(data, records, lines):
    """No power transaction was attempted. Do not invent PAS acknowledgements."""
    require(len(lines) >= 7 and lines[:2] == [report30.steps[0], b'link=0 verified=340 notified=1'])
    require(b'T733 DPU surface: ready CB4 ' in data[:records[0].start()])
    setup = lines[2:-5]
    if setup and re.fullmatch(rb'control prior=[01] rc=[0-9a-f]{1,8}', setup[0]):
        setup = setup[1:]
    # Only the read-only portion of Radio::valid can precede this record.
    # A mapping failure can occur immediately after the GPU report.
    if setup and setup[-1] == b'mapping refused':
        require(len(setup) == 2)
        setup = setup[:-1]
    require(len(setup) <= 4)
    for line, pattern in zip(setup, (rb'gpu=\d{1,10} zap=\d{1,10}', report30.setup[2],
                                     report30.setup[3], rb'power=[01] slot=\d{1,10} prior=\d{1,10},\d{1,10},\d{1,10} mailbox=\d{1,10}')):
        require(re.fullmatch(pattern, line))
    require(lines[-5:] == [
        b'inactive=1 pending=0 processor=0 dma_empty=1',
        b'pas_init=0 started=0 safe=0 runner=0',
        b'drain=0 pas=0 rails=0 off=0 detach=0 clean=0',
        b'return_ready=1', b'worker result=5'])
    require(not any(x in data for x in (b'T733 pen: pin release failed', b'T733 pen: handoff failed',
                                         b'T733 pen: stop timeout', b'T733 pen: supply timeout')))
    return dict(return_ready=True, startup='failed', step='preflight', outcome='inactive',
                error=None, drain=0, pas=0, rails=0, off=0, detach=0)


def before_driver(data, records, lines, version):
    """PAS ran but no controller thread or IRQ lease ever acquired the channel."""
    require(len(lines) > 8 and lines[-8] == b'PAS begin=6')
    prior = lines[:-8]
    require(prior.count(b'processor=1') == 1)
    events = prior[prior.index(b'processor=1'):]
    require(events in ([b'processor=1'], [b'processor=1', b'link_ready=1'],
                       [b'processor=1', b'link_ready=1', b'mapped=1']))
    require(report30.check(data[:records[-8].start()], waiting=True, version=version) is None)
    scm = SCM.fullmatch(lines[-7])
    require(scm and int(scm[1]) <= 4096 and int(scm[2]) <= 20 and scm[3] == b'0')
    require(lines[-6] == b'PAS op=6 transport=0 rc=0')
    host = re.fullmatch(rb'no_host=1 launch_failed=([01]) irq_unused=1 pending=0 processor=0 '
                        rb'armed=([01]) dma_off=1', lines[-5])
    end = END.fullmatch(lines[-4])
    require(host and end and end[1] == b'1')
    launch, armed = map(int, host.groups())
    error = int(end[2])
    require(not launch or (error and armed))
    require(not armed or len(events) >= 2)
    require(not error or len(events) == 3)
    require(len(events) < 3 or armed)
    require(lines[-3:] == [b'drain=1 pas=1 rails=1 off=1 detach=1 clean=0',
                            b'return_ready=1', b'worker result=5'])
    require(not any(x in data for x in (b'T733 pen: pin release failed', b'T733 pen: handoff failed',
                                         b'T733 pen: stop timeout', b'T733 pen: supply timeout')))
    return dict(return_ready=True, startup='failed', step='before-driver', outcome='no-controller',
                error=error, launch_failed=bool(launch), armed=bool(armed),
                drain=1, pas=1, rails=1, off=1, detach=1)


def review(data, version):
    """Inspect a failed startup, keeping inactive and stopped hardware distinct."""
    require(version in RADIO)
    cycle.system_health(data, 'wpss%d' % version)
    for name in (b't733-build=', b't733-wlan=', b't733-usb-return='):
        require(data.count(name) == 1)
    require(not any(signal in data for signal in (b'T733 RETURN ', b'T733 WPSS', b'T733 DPU surface: fault=')))
    prefix = report30.prefix
    records = list(re.finditer(prefix + rb'([^\r\n\0]{1,239})(?=[\r\n\0])', data))
    require(len(records) == data.count(prefix))
    lines = [m[1] for m in records]
    if version >= 51 and any(line.startswith(b'inactive=') for line in lines):
        return inactive(data, records, lines)
    if version >= 53 and any(line.startswith(b'no_host=') for line in lines):
        return before_driver(data, records, lines, version)
    require(lines.count(b'driver=1') == 1)
    start = lines.index(b'driver=1')
    report30.check(data[:records[start].end()+1], waiting=True, version=version)
    tail = lines[start+1:]
    require(len(tail) >= 5 and tail[-1] == b'worker result=5')
    ready = False
    if version>=32:
        require(tail[-2] in (b'return_ready=0', b'return_ready=1'))
        ready = tail.pop(-2) == b'return_ready=1'
        require(len(tail) >= 5)
    end, flags = END.fullmatch(tail[-3]), FLAGS.fullmatch(tail[-2])
    require(end and flags)
    safe, error = map(int, end.groups())
    drained, stopped, rails, off, detached = map(int, flags.groups())
    require(error != 0)
    body = tail[:-3]
    if drained:
        require(len(body) >= 5 and body[-3] == b'PAS begin=6')
        scm, pas = SCM.fullmatch(body[-2]), PAS.fullmatch(body[-1])
        require(scm and pas and int(scm[1]) <= 4096 and int(scm[2]) <= 20)
        require((int(pas[1]) != 0) == (pas[2] == b'unknown'))
        require(stopped == (scm[3] == b'0' and int(pas[1]) == 0 and int(pas[2]) == 0))
        body = body[:-3]
    require(stopped <= drained and max(rails, off, detached) <= stopped and safe <= min(rails, off))

    # AthBoard emits a diagnostic and phase pair on each transition in 31.
    i = 0
    previous = 0
    draining = False
    step = None
    wire = pending = None
    while i < len(body):
        if version>=31:
            diag = report30.detail.fullmatch(body[i])
            require(diag and i+1 < len(body))
            index, wire, pending = map(int, (diag[1], diag[7], diag[8]))
            require(index < len(STEPS) and wire <= 10 and step in (None, 0, index))
            step = index
            i += 1
        phase = report30.phase.fullmatch(body[i])
        require(phase and int(phase[1]) >= previous)
        previous = int(phase[1])
        i += 1
        if i < len(body) and body[i].startswith(b'state='):
            state = report30.state.fullmatch(body[i])
            require(state and int(state[1]) == (5 if i == len(body)-1 else 3))
            require(int(state[2]) == int(state[3]) == 0)
            if i == len(body)-1:
                require(int(state[4]) == error)
            else:
                require(not draining and int(state[4]) in (0, error))
                draining = True
            i += 1
    require(body[-1].startswith(b'state='))
    if drained:
        require(previous == 6 and (version == 30 or (wire, pending) == (9, 0)))
    if not drained:
        outcome = 'drain-unconfirmed'
    elif not stopped:
        outcome = 'pas-unconfirmed'
    elif not safe:
        outcome = 'power-unconfirmed'
    elif not detached:
        outcome = 'detach-unconfirmed'
    else:
        outcome = 'cleanup-reported'
    require(not ready or outcome == 'cleanup-reported')
    return dict(return_ready=ready, startup='failed', error=error, step='unavailable' if step is None else STEPS[step],
                outcome=outcome, drain=drained, pas=stopped, rails=rails, off=off, detach=detached)


def main(args):
    if len(args) != 2 or args[0] not in tuple(map(str,RADIO)) or not re.fullmatch(
            r't733-[0-9]{8}T[0-9]{6}\.[0-9]{6}Z\.raw', args[1]):
        raise SystemExit('Usage: review_stop.py VERSION capture-basename')
    root = Path(__file__).resolve().parents[2] / 'logs/t733-console'
    path = root / args[1]
    try:
        require(not path.is_symlink() and path.is_file())
        record = review(path.read_bytes(), int(args[0]))
    except (OSError, ValueError):
        raise SystemExit('Unknown stop status. No device action.')
    print('Offline evidence only.', *(f'{key}={value}' for key, value in record.items()))


if __name__ == '__main__':
    main(sys.argv[1:])

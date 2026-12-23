"""Local passive scan only. Accept a single fresh, ordered activation."""
from pathlib import Path
import re,time,sys
from radio_versions import RADIO
prefix=b'T733 WLAN '
steps=(b'preflight=0 samples=3',b'processor=1',b'link_ready=1',b'mapped=1',b'driver=1')
setup=[rb'link=0 verified=340 notified=1',rb'gpu=7 zap=6',
       rb'resources groups=4 count=66 seen=7 invalid=0 smpb=186',
       rb'vrm valid=1 xo=40000 cx=40100 rf=40200',
       rb'power=1 slot=1 prior=2,2,3 mailbox=[1-9][0-9]*']
for op in (b'1',b'2',b'5'):
    setup.extend([rb'PAS begin='+op,rb'SCM op='+op+rb' resumes=[0-9]+ busy_retries=[0-9]+ pending=0',
                  rb'PAS op='+op+rb' transport=0 rc=0'])
phase=re.compile(rb'phase=([1-6]) normal=([0-9]+) off=([0-9]+) bus=([0-9]+) fail=([0-9]+) irq=([0-9]+) denied=([0-9]+)')
state=re.compile(rb'state=([0-5]) channels=([0-9]{1,3}) stations=([0-9]{1,3}) error=(-?[0-9]+)')
detail=re.compile(rb'step=([0-9]{1,2}) warnings=([0-9]{1,9}) errors=([0-9]{1,9}) unknown=([0-9]+) closed=([0-9]+) early=([0-9]+) wire=([0-9]{1,2}) pending=([01])')
def check(data,*,waiting=False,emit=None,version=30):
    if version not in RADIO:raise ValueError('Unsupported build')
    if any(k in data for k in (b'panic(cpu',b'T733 PANIC',b'initproc exited',b'persistent store refused',b'Data refused',b'T733 WPSS',
            b't733-wpss-probe=',b'T733 DPU surface: fault=',b'reloading after unclean unmount',
            b'T733 RETURN accepted',b'T733 RETURN draining wifi')):
        raise ValueError('Unexpected boot, return or hardware fault')
    if re.search(rb'(?:write-error|command-timeouts)=[1-9]',data):
        raise ValueError('Storage fault')
    count=0
    position=0
    requested=False
    prev=0
    seen=None
    diag=None
    for match in re.finditer(prefix+rb'([^\r\n\0]*)(?=[\r\n\0])',data):
        line=match[1]
        if line.startswith((b'preflight=',b'processor=',b'link_ready=',b'mapped=',b'driver=')):
            if count>=len(steps) or line!=steps[count]:raise ValueError('Incorrect wireless activation sequence')
            if not count and b'T733 DPU surface: ready CB4 ' not in data[:match.start()]:
                raise ValueError('No prior display handoff')
            if count==1 and position!=len(setup):raise ValueError('Incomplete PAS setup')
            count+=1
            if emit:emit(line)
        elif version>=31 and line.startswith(b'step='):
            m=detail.fullmatch(line)
            if not m or count!=len(steps) or diag is not None or seen:raise ValueError('Invalid driver counters')
            diag=tuple(map(int,m.groups()))
            step,warn,errors,unknown,closed,early,wire,pending=diag
            if emit:emit(line)
            if step or errors or unknown or closed or early or wire>=9:
                raise ValueError('Driver fault or early shutdown')
        elif line.startswith(b'phase='):
            m=phase.fullmatch(line)
            if not m or count!=len(steps):raise ValueError('Invalid driver phase')
            p,normal,off,bus,fail,irq,denied=map(int,m.groups())
            if emit:emit(line)
            if p<prev or p>4 or fail or irq or denied or off:raise ValueError('Driver stopped or reported an error')
            if version>=31:
                if not diag or (p==4 and (diag[6:]!=(8,0) or normal!=1 or bus!=1)):
                    raise ValueError('Normal mode or bus not confirmed')
                diag=None
            prev=p
        elif line.startswith(b'state='):
            m=state.fullmatch(line)
            if not m or seen or prev!=4 or diag is not None:raise ValueError('Unexpected service state')
            number,channels,stations,error=map(int,m.groups())
            if emit:emit(line)
            if number!=2 or not 1<=channels<=64 or stations>128 or error:raise ValueError('Scan did not complete')
            seen=dict(channels=channels,stations=stations,serving=True)
        elif count==1 and position==1 and not requested and re.fullmatch(rb'control prior=[01] rc=0',line):
            requested=True
        elif count==1 and position<len(setup) and re.fullmatch(setup[position],line):
            if line.startswith(b'SCM '):
                nums=re.fullmatch(rb'SCM op=[125] resumes=([0-9]{1,4}) busy_retries=([0-9]{1,2}) pending=0',line)
                if not nums or int(nums[1])>4096 or int(nums[2])>20:
                    raise ValueError('Out-of-range firmware retries')
            position+=1
            if line.startswith(b'PAS op=') and emit:emit(line)
        else:
            raise ValueError('Radio worker stopped or unexpected report')
    if not seen and not waiting:raise ValueError('No validated passive scan')
    return seen

def observe(name,seconds,version=30):
    if version not in RADIO:raise ValueError("Unsupported observer")
    import cycle
    if not re.fullmatch(r't733-[0-9]{8}T[0-9]{6}\.[0-9]{6}Z\.raw',name):raise ValueError('Invalid name')
    root=Path(__file__).resolve().parents[2]
    cap=root/'logs/t733-console'/name
    stamp=(root/f'device/build/wpss{version}/verified').stat().st_mtime
    deadline=time.monotonic()+min(seconds,340)
    printed=set()
    def log(line):
        if line not in printed:
            print('WLAN',line.decode('ascii'),flush=True)
            printed.add(line)
    before=b''
    power_since=None
    radio_since=None
    while time.monotonic()<deadline:
        if cap.stat().st_mtime<stamp or cap!=max(cap.parent.glob('t733-*.raw')):raise ValueError('Stale or changed session')
        data=cap.read_bytes()
        if not data.startswith(before):raise ValueError('Capture truncated')
        before=data
        if check(data,waiting=True,emit=log,version=version):
            cycle.validate(data,f'wpss{version}')
            return
        if prefix+b'power=1' in data and power_since is None:power_since=time.monotonic()
        if prefix+b'processor=1' in data and radio_since is None:radio_since=time.monotonic()
        if power_since is not None and radio_since is None and time.monotonic()-power_since>18:
            raise TimeoutError('No wireless firmware activation in power window')
        if radio_since is not None and time.monotonic()-radio_since>120:
            raise TimeoutError('No station service in radio window')
        time.sleep(.5)
    raise TimeoutError('No verified scan before deadline')
if __name__=='__main__':
    if not __debug__ or len(sys.argv) not in (3,4):raise SystemExit(2)
    observe(sys.argv[2],int(sys.argv[1]),int(sys.argv[3]) if len(sys.argv)==4 else 30)

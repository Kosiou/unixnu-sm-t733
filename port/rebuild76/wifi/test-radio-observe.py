"""Model only the service transition. No device, network names or station identities."""
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch
import cycle,report30
def check(data):
    return cycle.validate(data,'wpss30')['survey']
def deny(data):
    try:check(data)
    except ValueError:return
    raise AssertionError('unsafe report accepted')
args=b't733-build=76b-wpss30 t733-usb-return=1 t733-wlan=1\n'
health=b'disk1s1 mount-complete volume Data\nexec-success pid=27 name=SpringBoard\nT733 DPU surface: ready CB4 test\n'
def line(s):return b'T733 WLAN '+s+b'\n'
seq=[line(report30.steps[0]),line(b'link=0 verified=340 notified=1'),line(b'gpu=7 zap=6'),
     line(b'resources groups=4 count=66 seen=7 invalid=0 smpb=186'),line(b'vrm valid=1 xo=40000 cx=40100 rf=40200'),
     line(b'power=1 slot=1 prior=2,2,3 mailbox=728')]
for i in (1,2,5):
    seq.extend([line(b'PAS begin=%d'%i),line(b'SCM op=%d resumes=3 busy_retries=0 pending=0'%i),
                line(b'PAS op=%d transport=0 rc=0'%i)])
seq.extend([line(x) for x in report30.steps[1:]])
seq.append(line(b'phase=4 normal=1 off=0 bus=1 fail=0 irq=0 denied=0'))
seq.append(line(b'state=2 channels=14 stations=3 error=0'))
good=args+health+b''.join(seq)
assert check(good)==dict(channels=14,stations=3,serving=True)
assert check(good.replace(b'stations=3',b'stations=0'))['stations']==0
assert check(good.replace(seq[2],line(b'control prior=0 rc=0')+seq[2]))['serving']
assert check(good.replace(seq[-2],seq[-2].replace(b'phase=4',b'phase=2')+seq[-2]))['serving']
for l in seq:
    deny(good.replace(l,b''))
    if not l.startswith(b'T733 WLAN phase'):deny(good.replace(l,l*2))
for a,b in [(b'wlan=1',b'wlan=0'),(b'power=1',b'power=0'),(b'pending=0',b'pending=1'),(b'resumes=3',b'resumes=4097'),(b'busy_retries=0',b'busy_retries=21'),
            (b'rc=0',b'rc=2'),(b'channels=14',b'channels=0'),(b'channels=14',b'channels=65'),
            (b'stations=3',b'stations=129'),(b'error=0',b'error=-1'),(b'fail=0',b'fail=1'),
            (b'denied=0',b'denied=1'),(b'irq=0',b'irq=1'),(b'phase=4',b'phase=3')]:
    deny(good.replace(a,b))
for x in (line(b'worker result=5'),line(b'PAS begin=6'),b'panic(cpu',b'T733 RETURN draining wifi',
          b't733-wpss-probe=29',b'T733 WPSS29 bank=0',b'write-error=1'):
    deny(good+x)
for i in range(len(seq[-1])):
    partial=good[:-len(seq[-1])]+seq[-1][:i]
    assert report30.check(partial,waiting=True) is None
    deny(partial)
with TemporaryDirectory() as tmp:
    root=Path(tmp)
    dest=root/'device/build/wpss30'
    dest.mkdir(parents=True)
    (dest/'verified').touch()
    logs=root/'logs/t733-console'
    logs.mkdir(parents=True)
    file=logs/'t733-20261222T000000.000001Z.raw'
    file.write_bytes(good)
    with patch.object(report30,'__file__',str(root/'rebuild76/wifi/report30.py')):
        report30.observe(file.name,5)
print('PASS full scan success, empty result, fragmented input, rejected PAS/USB/scan faults and mixed captures')
detail=line(b'step=0 warnings=1 errors=0 unknown=0 closed=0 early=0 wire=8 pending=0')
fresh=good.replace(b'wpss30',b'wpss31').replace(seq[-2],detail+seq[-2])
assert cycle.validate(fresh,'wpss31')['survey']['stations']==3
for bad in (fresh.replace(detail,b''),fresh.replace(detail,detail+detail),
            fresh.replace(b'bus=1',b'bus=0'),fresh.replace(b'normal=1',b'normal=0'),
            fresh.replace(b'wire=8',b'wire=9'),fresh.replace(b'step=0',b'step=8'),
            fresh.replace(b'closed=0',b'closed=1'),fresh.replace(b'pending=0',b'pending=1')):
    try:cycle.validate(bad,'wpss31')
    except ValueError:pass
    else:raise AssertionError('WPSS31 diagnostic fault ignored')
print('PASS WPSS31 requires fresh, consistent startup counters, permits no OFF or error')
fresh32=fresh.replace(b'wpss31',b'wpss32')
assert cycle.validate(fresh32,'wpss32')['survey']['channels']==14
for broken in (fresh32.replace(detail,b''),fresh32+line(b'return_ready=1'),
               fresh32.replace(b'wire=8',b'wire=9'),fresh32.replace(b'step=0',b'step=1')):
    try:cycle.validate(broken,'wpss32')
    except ValueError:pass
    else:raise AssertionError('WPSS32 startup fault ignored')
print('PASS WPSS32 simulated scan and hardware failure remain separate')
from radio_versions import CURRENT,TAG,PREVIOUS
active=fresh.replace(b'wpss31',TAG.encode())
assert CURRENT>=33 and cycle.validate(active,TAG)['survey']['channels']==14
for extra in (b'T733 PANIC', b'initproc exited', b'panic(cpu', b'T733 RETURN draining wifi',
              b't733-build=76b-'+PREVIOUS.encode(),line(b'return_ready=1')):
    try:cycle.validate(active+extra,TAG)
    except ValueError:pass
    else:raise AssertionError('Candidate ignored a conflicting session, stop or panic')
for retired in (f'wpss{n}' for n in range(30,CURRENT)):
    try:cycle.run(retired)
    except ValueError:pass
    else:raise AssertionError('Retired build allowed')
print('PASS',TAG,'validated scan, rejected panic, return and retired versions')
import return_after_stop
assert return_after_stop.serving(active,TAG)['stations']==3
for damaged in (active+b'T733 WLAN ',active+b'T733 RETURN denied\n',active+args,
                active+b'T733 PANIC\n',active.replace(b'wire=8',b'wire=9'),
                active.replace(TAG.encode(),PREVIOUS.encode())):
    try:return_after_stop.serving(damaged,TAG)
    except ValueError:pass
    else:raise AssertionError('Unsafe end of service accepted')
try:return_after_stop.check(active,TAG)
except ValueError:pass
else:raise AssertionError('Active service accepted as a released failure')

import wifi_status
snapshot=(b'T733 WIFI api get=7 set=2 denied=1 scan=1 result=3 join=1 unsupported=1 last=77 cfgcaps=1 cfgreads=3\n'
          b'T733 WIFI selection attempts=2 stage=7 error=0 leaves=1 lastset=77 matched=3 eligible=2 restricted=1\n'
          b'T733 WIFI radio channel=1 failed=0 auth=1 denied=0 timeout=0 assoc=1 refused=0 expired=0 ready=1 lost=0\n'
          b'T733 WIFI feedback missed=0 expired=0 acked=0 unconfirmed=0 noack=0 freed=0\n'
          b'T733 WIFI scan phase=4 power=1 busy=0 channels=14 stations=3 rejected=0 overflow=0 error=0\n'
          b'T733 WIFI registry stack=1 queries=2 interfaces=1 controllers=1 manager=0 denied=0 failed=0\n'
          b'T733 WIFI bsd up=1 running=1 inet=1 inet6=0 setflags=1 setaddr=1 media=4 on=1 off=0 protoerr=0 eventerr=0\n'
          b'T733 WIFI failures output=0 outerr=0 transmit=0 txerr=0 input=0 rxerr=0\n'
          b'T733 WIFI config media=3 early=0 active=1 failedget=0 error=0 cfgrole=1 mgrrole=1\n'
          b'T733 WIFI address association=1 discover=1 offer=1 request=1 ack=1 nak=0 arpout=2 arpin=1\n'
          b'T733 WIFI link joined=1 joining=0 error=0 carrier=1 ipv4=1 tx=123 rx=150 dropped=0 errors=0\n'
          b'T733 ECM: alt=1 filter=1a tx=65 rx=70 dropped=8\n')
stats=wifi_status.parse(snapshot)
assert stats['link']['tx']==123 and stats['link']['ipv4']==1 and stats['api']['result']==3
assert stats['api']['cfgcaps']==1 and stats['api']['cfgreads']==3
assert stats['selection']['attempts']==2 and stats['selection']['stage']==7
assert stats['selection']['eligible']==2 and stats['radio']['assoc']==1
assert stats['registry']['interfaces']==1 and stats['bsd']['inet']==1 and not stats['bsd']['inet6']
failed=snapshot.replace(b'input=0 rxerr=0',b'input=415 rxerr=50').replace(b'errors=0',b'errors=415')
assert wifi_status.parse(failed)['failures']['rxerr']==50
both=failed.replace(b'transmit=0 txerr=0',b'transmit=3 txerr=-1').replace(b'errors=415',b'errors=418')
assert wifi_status.parse(both)['failures']['txerr']==-1
rejected=snapshot.replace(b'stage=7 error=0',b'stage=6 error=45').replace(b'eligible=2',b'eligible=0')
assert wifi_status.parse(rejected)['selection']['error']==45
for part in range(len(snapshot)):
    assert wifi_status.parse(snapshot[:part]) is None
for old,new in [(b'ipv4=1',b'ipv4=2'),(b'carrier=1',b'carrier=0'),(b'joined=1',b'joined=0'),
                (b'stage=7',b'stage=8'),(b'stage=7',b'stage=5'),(b'lastset=77',b'lastset=1025'),
                (b'matched=3',b'matched=129'),(b'eligible=2',b'eligible=0'),(b'restricted=1',b'restricted=2'),
                (b'ready=1',b'ready=-1'),(b'WIFI radio',b'WIFI radio\nT733 WIFI radio'),
                (b'stack=1',b'stack=2'),(b'inet=1',b'inet=3'),(b'inet6=0',b'inet6=-1'),
                (b'transmit=0',b'transmit=1'),(b'input=0',b'input=1'),(b'rxerr=0',b'rxerr=2147483648'),
                (b'WIFI bsd',b'WIFI link'),(b'WIFI registry',b'WIFI registry\nT733 WIFI registry'),
                (b'phase=4',b'phase=6'),(b'get=7',b'get=-1'),(b'get=7',b'get=4294967296'),
                (b'tx=123',b'tx=18446744073709551616'),(b'stations=3',b'stations=129'),
                (b'WIFI api',b'WIFI scan'),(b'scan=1',b'scan=x'),(b'last=77',b'last=77 extra=1'),
                (b'WIFI link',b'BAD link'),(b'WIFI api',b'WIFI api\nT733 WIFI api')]:
    try:wifi_status.parse(snapshot.replace(old,new))
    except ValueError:pass
    else:raise AssertionError(old)
with TemporaryDirectory() as tmp:
    f=Path(tmp)/'t733-sim.raw'
    before=active+snapshot
    receipt=dict(ok=True,sent='network',offset=len(before),response_file=str(f))
    f.write_bytes(before+snapshot[:12])
    chunks=iter([snapshot[12:-1],snapshot[-1:]])
    def feed(_):
        with f.open('ab') as output:output.write(next(chunks))
    with patch('wifi_status.time.sleep',feed):
        assert wifi_status.wait(receipt,f,before,TAG,cycle.validate)==stats
    for change in (dict(sent='ufs'),dict(offset=True),dict(offset=len(before)-1),
                   dict(response_file='other.raw'),dict(ok=False)):
        try:wifi_status.wait(receipt|change,f,before,TAG,cycle.validate)
        except ValueError:pass
        else:raise AssertionError('Stale network data')
    for suffix in (b'T733 PANIC',b'initproc exited',snapshot):
        f.write_bytes(before+snapshot+suffix)
        try:wifi_status.wait(receipt,f,before,TAG,cycle.validate)
        except ValueError:pass
        else:raise AssertionError('Invalid network data')
print('PASS network command boundary, separate ECM counters, association, IPv4 and fragmented reply')

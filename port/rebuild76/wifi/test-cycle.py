import cycle
sample=b"""t733-build=76b-wpss21 t733-usb-return=1 t733-wpss-probe=21
T733 WPSS21 codec=1
T733 WPSS21 slots=64 banks=48 pages=128 empty=51 used=9 invalid=0
T733 WPSS21 wlan=0 wide=0 usb=1 ufs=1 dpu=1 slot=255,255 route=ffffffff,ffffffff
T733 WPSS21 cable cfg=0,0 levels=0 samples=3
T733 WPSS21 done=1
disk1s1 mount-complete volume Data
exec-success pid=27 name=SpringBoard
"""
def validate(data):
    return cycle.validate(data,'wpss21')['survey']
assert validate(sample)['levels']==0
assert validate(sample.replace(b'cfg=0',b'cfg=200'))['levels'] is None
for a,b in [(b'done=1',b'done=0'),(b'wide=0',b'wide=1'),(b'ufs=1',b'ufs=0'),(b'codec=1',b'codec=0'),
            (b'wlan=0',b'wlan=2'),(b'banks=48',b'banks=0'),(b'levels=0',b'levels=4'),
            (b'samples=3',b'samples=2'),(b'usb-return=1',b'usb-return=11'),(b'pid=27',b'pid=27 write-error=1')]:
    try:validate(sample.replace(a,b))
    except ValueError:continue
    raise AssertionError(a)
print('PASS WPSS21 capture, non-input pins and 10 rejections')
def reject(fn,*args):
    try:fn(*args)
    except ValueError:return
    raise AssertionError('unexpected successful validation')
usb=(b't733-build=76b-wpss22 t733-usb-return=1 t733-wpss-probe=22\n'
     b'T733 WPSS22 usb-routes=0\ndisk1s1 mount-complete volume Data\n'
     b'exec-success pid=27 name=SpringBoard\n')
assert cycle.validate(usb,'wpss22')['survey']['usb_routes_verified']
for item in (b'panic(cpu',b'Data refused',b'persistent store refused',b't733-wpss-probe=21',
             b't733-build=76b-wpss20',b't733-usb-return=0',b'T733 WPSS21 codec=1\n',
             b'T733 WPSS22 usb-routes=0\n',b'T733 WPSS22 usb-routes='):
    reject(cycle.validate,usb+item,'wpss22')
for n in (1,2,3,*range(100,177)):
    reject(cycle.validate,usb.replace(b'routes=0',b'routes='+str(n).encode()),'wpss22')
ufs=(b'NativeUfs: queue-us=0 hardware-us=456 admission-timeouts=0 command-timeouts=0 '
     b'aborted=0 abort-failures=0 lun-resets=0 offline=0 barrier=0 recovering=0 write-error=0 '
     b'failure-IS=0 failure-DB=0 HCE-after-stop=0\n')
cycle.fresh_ufs(ufs)
for n in range(len(ufs)):reject(cycle.fresh_ufs,ufs[:n])
reject(cycle.fresh_ufs,ufs+ufs)
for key in ufs.split()[3:]:reject(cycle.fresh_ufs,ufs.replace(key,key[:-1]+b'1'))
print('PASS USB route capture, mixed boot arguments, late panic and incomplete or failed UFS reports')
receipt=dict(ok=True,sent='ufs',response_file='capture.raw',offset=len(usb+ufs))
assert cycle.ufs_boundary(receipt,'capture.raw',usb,usb+ufs+ufs)==ufs
reject(cycle.ufs_boundary,receipt,'capture.raw',usb,usb+ufs)
for diff in (dict(ok=1),dict(sent='status'),dict(response_file='other.raw'),dict(offset=True),
             dict(offset=len(usb)-1),dict(offset=-1),dict(offset=0.1),dict(offset=None)):
    reject(cycle.ufs_boundary,receipt|diff,'capture.raw',usb,usb+ufs+ufs)
reject(cycle.ufs_boundary,receipt,'capture.raw',usb,b'x'+usb+ufs+ufs)
print('PASS command-boundary check including stale UFS output before the request')
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch
with TemporaryDirectory() as tmp:
    f=Path(tmp)/'capture.raw'
    f.write_bytes(usb+ufs)
    r=receipt|dict(response_file=str(f))
    parts=iter((b'trace\n'+ufs[:45],ufs[45:-1],ufs[-1:]))
    def feed(_):
        with f.open('ab') as out:out.write(next(parts))
    with patch('cycle.time.sleep',feed):
        assert cycle.wait_ufs(r,f,usb,'wpss22')==usb+ufs+b'trace\n'+ufs
    for suffix in (b'panic(cpu',ufs+ufs,ufs.replace(b'aborted=0',b'aborted=1')):
        f.write_bytes(usb+ufs+suffix)
        reject(cycle.wait_ufs,r,f,usb,'wpss22')
    f.write_bytes(usb+ufs+ufs[:-1])
    try:cycle.wait_ufs(r,f,usb,'wpss22',timeout=.02)
    except TimeoutError:pass
    else:raise AssertionError('accepted truncated UFS')
print('PASS fragmented query, delayed completion, late panic, duplicate, unhealthy and timed out reports')
with TemporaryDirectory() as tmp:
    f=Path(tmp)/'usb.raw'
    ack=dict(ok=True,sent='ping',response_file=str(f),offset=len(usb))
    pong=b'T733 DEBUG: pong T733DBG001\n'
    # A partial first line can produce help before the framed ping.
    tail=b'T733 DEBUG: commands help status ping\n'+pong
    f.write_bytes(usb+tail)
    assert cycle.wait_ping(ack,f,usb,'wpss22')==usb+tail
    for change in (dict(offset=True),dict(offset=0),dict(response_file='other'),dict(sent='ufs')):
        reject(cycle.wait_ping,ack|change,f,usb,'wpss22')
    for extra in (ufs,pong,b'panic(cpu'):
        f.write_bytes(usb+tail+extra)
        reject(cycle.wait_ping,ack,f,usb,'wpss22')
    f.write_bytes(usb+tail[:-1])
    try:cycle.wait_ping(ack,f,usb,'wpss22',timeout=.02)
    except TimeoutError:pass
    else:raise AssertionError('accepted partial reply')
print('PASS first passive ping sync and stale, mixed, partial or duplicate responses')
board=usb.replace(b'22',b'23').replace(b'usb-routes=0',b'bank-check=0 samples=3 cable=0')
for v in range(4):
    test=board.replace(b'cable=0',b'cable=%d'%v)
    assert cycle.validate(test,'wpss23')['survey']==dict(samples=3,bank_idle=True,cable=v)
for field,value in [(b'bank-check=0',b'bank-check=1'),(b'samples=3',b'samples=2'),(b'cable=0',b'cable=-1'),
                    (b'cable=0',b'cable=04'),(b'cable=0',b'cable=4'),(b'cable=0',b'cable=')]:
    reject(cycle.validate,board.replace(field,value),'wpss23')
for extra in (board,usb,b'T733 WPSS23 ',b'T733 WPSS21 done=1\n'):
    reject(cycle.validate,board+extra,'wpss23')
print('PASS board preflight summaries and mixed or failed reports')

sample24=board.replace(b'23',b'24').replace(b'bank-check=0 samples=3 cable=0',b'survey=0 samples=3 classes=0 va64=1 cable=0')
import itertools
for roots in itertools.product(range(3),repeat=6):
    num=sum(r<<(i*2) for i,r in enumerate(roots))
    data=sample24.replace(b'classes=0',b'classes=%d'%num)
    result=cycle.validate(data,'wpss24')['survey']
    assert result['roots']==[roots[j:j+2] for j in (0,2,4)]
reject(cycle.validate,sample24+b'panic(cpu','wpss24')
reject(cycle.validate,sample24.replace(b'survey=0',b'survey=7'),'wpss24')
reject(cycle.validate,board.replace(b'bank-check=0 samples=3 cable=0',b'bank-check=7 samples=0 cable=-1'),'wpss23')
print('PASS 729 decoded WPSS24 layouts, failures stay stopped')
audit=board.replace(b'23',b'25').replace(b'bank-check=0 samples=3 cable=0',b'audit=0 samples=3 active=16 dpu=1 layout=262144 shape=5592402 cable=0')
for i in range(1024):
    x=audit.replace(b'active=16 dpu=1',b'active=%d dpu=%d'%(i,(i>>4)&1))
    report=cycle.validate(x,'wpss25')['survey']
    assert report['active']==[k for k in range(10) if i>>k&1]
    assert report['classes']==[2,5,5,5,5,5] and report['display_match']==bool(i&16)
for field,value in [(b'active=16',b'active=0'),(b'active=16',b'active=1024'),(b'dpu=1',b'dpu=2'),
                    (b'layout=262144',b'layout=16777216'),(b'layout=262144',b'layout=786432'),
                    (b'shape=5592402',b'shape=15'),(b'shape=5592402',b'shape=0'),(b'cable=0',b'cable=-2')]:
    reject(cycle.validate,audit.replace(field,value),'wpss25')
reject(cycle.validate,audit+sample24,'wpss25')
print('PASS WPSS25 activity masks, inconsistent summaries and cross-version rejection')
busy=b'NativeUfs: snapshot queue-lock-busy\n'
for data in (busy,busy+ufs,ufs+busy):
    try:cycle.fresh_ufs(data)
    except cycle.BusySnapshot:pass
    else:raise AssertionError('ambiguous UFS report')
with TemporaryDirectory() as tmp:
    f=Path(tmp)/'capture.raw'
    f.write_bytes(usb+busy)
    r=receipt|dict(response_file=str(f),offset=len(usb))
    try:cycle.wait_ufs(r,f,usb,'wpss22',timeout=.5)
    except cycle.BusySnapshot:pass
    else:raise AssertionError('lock contention misclassified')
print('PASS snapshot contention, immediate stop and ambiguous UFS report rejection')
late=audit.replace(b'25',b'26')+b'T733 DPU surface: ready CB4 test\nT733 WPSS26 dma=0\n'
assert cycle.validate(late,'wpss26')['survey']['dma_discarded']
for field,value in ((b'dma=0',b'dma=24'),(b'active=16',b'active=17'),(b'dpu=1',b'dpu=0'),
                    (b'ready CB4',b'not ready'),(b'dma=0',b'bad'),(b'audit=0',b'audit=18')):
    reject(cycle.validate,late.replace(field,value),'wpss26')
for bad in (late+late,late+audit,late[:-1],late+busy+b'T733 WPSS26 '):
    reject(cycle.validate,bad,'wpss26')
print('PASS WPSS26 late DPU, reserved owner and inactive RAM lifecycle reports')
format_args=board.replace(b'23',b'27').replace(b'T733 WPSS27 bank-check=0 samples=3 cable=0',b'')
format_dpu=b'T733 DPU surface: ready CB4 test\n'
format_report=b'T733 WPSS27 format=0 samples=3 view=0 restored=1\n'
for a in range(10):
    for b in range(10):
        x=format_report.replace(b'view=0',b'view=%d'%(a+16*b))
        assert cycle.validate(format_args+format_dpu+x,'wpss27')['survey']['view']==(a,b)
for x in (format_report*2,format_report+audit,format_report.replace(b'format=0',b'format=35'),
          format_report.replace(b'restored=1',b'restored=0'),format_report.replace(b'view=0',b'view=154'),
          format_report.replace(b'samples=3',b'samples=2'),format_report[:-1]):
    reject(cycle.validate,format_args+format_dpu+x,'wpss27')
reject(cycle.validate,format_args+format_report+format_dpu,'wpss27')
print('PASS 100 format summaries, missing or late DPU, invalid, incomplete and ambiguous restore')
with patch.object(cycle.runpy,'run_path',side_effect=AssertionError('retired build attempted device discovery')):
    reject(cycle.run,'wpss27')
print('PASS quarantined WPSS27 cannot enter device automation')
from report28 import check as cold
bank_args=format_args.replace(b'27',b'28')
bank_first=b'T733 WPSS28 audit=0 samples=3 active=16 dpu=1 layout=312076 shape=10066329 cable=0\n'
bank_last=b'T733 WPSS28 bank=0 detail=0\n'
bank=bank_args+format_dpu+bank_first+bank_last
assert cycle.validate(bank,'wpss28')['survey']['bank_retired']
for n in range(len(bank_last)):
    partial=bank_args+format_dpu+bank_first+bank_last[:n]
    assert cold(partial,waiting=True) is None
    reject(cycle.validate,partial,'wpss28')
for n in range(1,32):
    reject(cycle.validate,bank.replace(b'bank=0',b'bank=%d'%n),'wpss28')
for bad in (bank+bank_last,bank+format_report,bank.replace(b'detail=0',b'detail=1'),
            bank.replace(b'312076',b'312077'),bank.replace(b'10066329',b'10066328'),
            bank_args+bank_first+format_dpu+bank_last,bank_args+format_dpu+bank_last+bank_first):
    reject(cycle.validate,bad,'wpss28')
print('PASS WPSS28 baseline, order, retirement and fragmented report rejections')
from report29 import check as cold
bank_args=format_args.replace(b'27',b'29')
bank_first=b'T733 WPSS29 audit=0 samples=3 active=16 dpu=1 layout=312076 shape=10066329 cable=0\n'
bank_last=b'T733 WPSS29 bank=0 detail=0\n'
bank=bank_args+format_dpu+bank_first+bank_last
assert cycle.validate(bank,'wpss29')['survey']['bank_retired']
for n in range(len(bank_last)):
    partial=bank_args+format_dpu+bank_first+bank_last[:n]
    assert cold(partial,waiting=True) is None
    reject(cycle.validate,partial,'wpss29')
for n in range(1,32):
    reject(cycle.validate,bank.replace(b'bank=0',b'bank=%d'%n),'wpss29')
for bad in (bank+bank_last,bank+format_report,bank.replace(b'detail=0',b'detail=1'),
            bank.replace(b'312076',b'312077'),bank.replace(b'10066329',b'10066328'),
            bank_args+bank_first+format_dpu+bank_last,bank_args+format_dpu+bank_last+bank_first):
    reject(cycle.validate,bad,'wpss29')
print('PASS WPSS29 baseline, order, retirement and fragmented report rejections')
with patch.object(cycle.runpy,'run_path',side_effect=AssertionError('retired build attempted device discovery')):
    reject(cycle.run,'wpss28')
    reject(cycle.run,'wpss30')
print('PASS quarantined WPSS28 and WPSS30 refused before device discovery')

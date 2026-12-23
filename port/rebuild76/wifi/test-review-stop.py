"""Offline records. No USB, real captures or network identifiers required."""
import report30
from review_stop import review


def record(*lines):
    return b''.join(report30.prefix+s+b'\n' for s in lines)


boot = (b't733-build=76b-wpss31 t733-usb-return=1 t733-wlan=1\n'
        b'disk1s1 mount-complete volume Data\nexec-success pid=27 name=SpringBoard\n'
        b'T733 DPU surface: ready CB4 test\n')
boot += record(report30.steps[0], b'link=0 verified=340 notified=1', b'gpu=7 zap=6',
               b'resources groups=4 count=66 seen=7 invalid=0 smpb=186',
               b'vrm valid=1 xo=40000 cx=40100 rf=40200', b'power=1 slot=1 prior=2,2,3 mailbox=728')


def pas(op):
    return record(b'PAS begin=%d'%op, b'SCM op=%d resumes=1 busy_retries=0 pending=0'%op,
                  b'PAS op=%d transport=0 rc=0'%op)


boot += pas(1)+pas(2)+pas(5)+record(*report30.steps[1:])
diag = b'step=5 warnings=1 errors=1 unknown=0 closed=8 early=0 wire=9 pending=0'
phase = b'phase=%d normal=1 off=1 bus=1 fail=1 irq=0 denied=8'
state = b'state=%d channels=0 stations=0 error=100'
start = boot+record(diag,phase%1,state%3,diag,phase%6,state%5)
end = record(b'pas_init=1 started=1 safe=1 runner=100',
             b'drain=1 pas=1 rails=1 off=1 detach=1 clean=0', b'worker result=5')
sample = start+pas(6)+end
result = review(sample,31)
assert result['outcome']=='cleanup-reported' and result['startup']=='failed' and result['step']=='service'
assert review(sample.replace(b'detach=1',b'detach=0'),31)['outcome']=='detach-unconfirmed'
unsafe = end.replace(b'safe=1',b'safe=0').replace(b'off=1',b'off=0')
assert review(start+pas(6)+unsafe,31)['outcome']=='power-unconfirmed'
nostop = unsafe.replace(b'pas=1 rails=1',b'pas=0 rails=0').replace(b'detach=1',b'detach=0')
assert review(start+pas(6).replace(b'rc=0',b'rc=1')+nostop,31)['outcome']=='pas-unconfirmed'
nodrain = boot+record(diag,phase%1,state%5)+nostop.replace(b'drain=1',b'drain=0')
assert review(nodrain,31)['outcome']=='drain-unconfirmed'
assert review(nodrain.replace(b'wpss31',b'wpss30').replace(record(diag),b''),30)['step']=='unavailable'


def reject(data):
    try:
        review(data,31)
    except ValueError:
        return
    raise AssertionError('Unexpected stop classification')


for a,b in [(pas(6), b''),(pas(6),pas(6)*2),(b'rc=0',b'rc=1'),(b'wire=9',b'wire=8'),
            (b'pending=0',b'pending=1'),(b'phase=6',b'phase=5'),(b'runner=100',b'runner=0'),
            (b'clean=0',b'clean=1'),(b'pas=1',b'pas=0'),(b'worker result=5',b'worker result=0'),
            (record(diag),b''),(b'drain=1',b'drain=0'),(b'channels=0',b'channels=1'),
            (b'rails=1',b'rails=0'),(b'state=5',b'state=2'),(b'wpss31',b'wpss30')]:
    reject(sample.replace(a,b))
reject(sample.replace(record(diag,phase%1,state%3),record(diag,phase%1,state%3)*2))
for extra in (b'panic(cpu', b'T733 DPU surface: fault=1', b'T733 RETURN accepted', record(b'unknown'), b'T733 WLAN ', sample):
    reject(sample+extra)
for n in range(1,len(pas(6)+end)+1):
    reject(sample[:-n])
try:
    report30.check(sample,version=31)
except ValueError:
    pass
else:
    raise AssertionError('Cleanup accepted as a scan')
print('PASS offline startup failure review, five outcomes, incomplete and mixed records rejected')

# A kernel-confirmed release can permit a separate return, never a successful scan.
from return_after_stop import check
from pathlib import Path
from tempfile import TemporaryDirectory
import cycle
kernel32=sample.replace(b'wpss31',b'wpss32').replace(record(b'worker result=5'),
                                                 record(b'return_ready=1',b'worker result=5'))
assert check(kernel32,'wpss32')['outcome']=='cleanup-reported'
for a,b in [(b'return_ready=1',b'return_ready=0'),(record(b'return_ready=1'),b''),
            (b'wpss32',b'wpss31'),(b'worker result=5',b'worker result=0'),
            (b'safe=1',b'safe=0'),(b'pas=1',b'pas=0'),(b'drain=1',b'drain=0'),
            (b'detach=1',b'detach=0'),(b'rails=1',b'rails=0'),(b'wire=9',b'wire=8'),
            (b'pending=0',b'pending=1'),(b'clean=0',b'clean=1'),(b'off=1 detach',b'off=0 detach')]:
    try:check(kernel32.replace(a,b),'wpss32')
    except ValueError:pass
    else:raise AssertionError(a)
try:cycle.validate(kernel32,'wpss32')
except ValueError:pass
else:raise AssertionError('Cleanup accepted as Wi-Fi service')
with TemporaryDirectory() as tmp:
    f=Path(tmp)/'capture.raw'
    ping=kernel32+b'T733 DEBUG: pong T733DBG001\n'
    f.write_bytes(ping)
    receipt=dict(response_file=str(f),ok=True,offset=len(kernel32),sent='ping')
    assert cycle.wait_ping(receipt,f,kernel32,'wpss32',check_capture=check)==ping
    reply=(b'NativeUfs: queue-us=0 hardware-us=12 admission-timeouts=0 command-timeouts=0 '
           b'aborted=0 abort-failures=0 lun-resets=0 offline=0 barrier=0 recovering=0 write-error=0 '
           b'failure-IS=0 failure-DB=0 HCE-after-stop=0\n')
    receipt.update(sent='ufs',offset=len(ping))
    for bad in (b'',b'panic(cpu',b'T733 RETURN accepted',b'command-timeouts=1',reply):
        f.write_bytes(ping+reply+bad)
        try:cycle.wait_ufs(receipt,f,ping,'wpss32',check_capture=check)
        except ValueError:assert bad
        else:assert not bad
print('PASS WPSS32 separate return requires full stop, fresh sync and fresh storage evidence')
from radio_versions import TAG,PREVIOUS
active=kernel32.replace(b'wpss32',TAG.encode())
assert check(active,TAG)['return_ready']
for data in (active+b'T733 PANIC',active+b'initproc exited',active+b'panic(cpu',
             active.replace(b'pas=1',b'pas=0'),active.replace(b'return_ready=1',b'return_ready=0'),
             active.replace(TAG.encode(),PREVIOUS.encode()),active+record(b'PAS begin=6')):
    try:check(data,TAG)
    except ValueError:pass
    else:raise AssertionError('Panic, wrong release or incomplete hardware release')
print('PASS',TAG,'verified failure allows a separate return only with healthy system')
from return_after_stop import serving
try:serving(active,TAG)
except ValueError:pass
else:raise AssertionError('Failed startup accepted as service')
from review_shutdown import inspect
data=(b'vfs_unmountall(nonsystem) start\n'
      b'disk1s1 unmounting volume Data\n'
      b'disk1 nx_num_vols_mounted is 0\n')
root=(b'disk3s1 unmounting volume SystemCryptex\n'
      b'disk3 nx_num_vols_mounted is 0\n')
next_pass=b'vfs_unmountall(nonsystem) end\ncontinuing\nvfs_unmountall(system) start\n'
events=(pas(6)+record(b'drain=1 pas=1 rails=1 off=1 detach=1 clean=1',b'return_ready=1')+
        b'T733 RETURN accepted\n')
tracked=events+data+next_pass+root+b'vfs_unmountall(system) end\n'
late=inspect(tracked)
assert late['data_unmounted'] and late['systemos']=='after-init-suspend' and not late['panic_or_init_fault']
assert late['system_pass_ended'] and late['active_radio_stop_observed']
assert inspect(tracked.replace(b'\n',b'\r\n'))==late
apfs=tracked.replace(b'volume Data\n',b'volume Data, requested by: kernel_task (pid 0)\n')
apfs=apfs.replace(b'volume SystemCryptex\n',
                  b'volume DawnUpdate21H461.J120J121J207J208SystemCryptex, requested by: kernel_task (pid 0)\n')
assert inspect(apfs)==late
assert inspect(tracked.replace(b'SystemCryptex',b'Other'))['systemos']=='unknown'
assert not inspect(tracked.replace(b'volume Data',b'volume Database'))['data_unmounted']
assert inspect(tracked.replace(b'continuing\n',b'other: continuing\n'))['systemos']=='unknown'
assert inspect(tracked.replace(b'continuing\n',b'continuing\ncontinuing\n'))['systemos']=='unknown'
assert inspect(tracked.replace(b'0\n',b'01\n'))['systemos']=='unknown'
assert inspect(tracked.replace(b'\n'+root,b'\nvfs_unmountall(system) end\n'+root))['systemos']=='unknown'
assert inspect(data+next_pass+root[:-1])['systemos']=='unknown'
assert not inspect(tracked[:-1])['system_pass_ended']
assert not inspect(events[:-1])['active_radio_stop_observed']
assert inspect(data+root+next_pass)['systemos']=='early'
assert not inspect(tracked+events)['active_radio_stop_observed']
assert inspect(tracked+b'T733 PANIC')['panic_or_init_fault']
for missing in (b'continuing\n',b'disk3 nx_num_vols_mounted is 0',b'vfs_unmountall(system) start'):
    assert inspect(tracked.replace(missing,b''))['systemos']=='unknown'
print('PASS two shutdown passes distinguished from early, incomplete and duplicate records')
assert all(not late[name] for name in ('unmount_failures','unmount_busy','unmount_timeouts',
                                       'unmount_error_record_incomplete'))
busy=b'Unmount of /private/path with spaces failed (16)\n'
timeout=b'Unmounting timed out\n'
attempts=busy*2+b'Unmount of /another failed (5)\n'+timeout
retried=tracked.replace(root,attempts+root)
errors=inspect(retried)
assert errors['system_pass_ended'] and errors['systemos']=='after-init-suspend'
assert errors['unmount_failures']==3 and errors['unmount_busy']==2 and errors['unmount_timeouts']==1
assert not errors['unmount_error_record_incomplete'] and 'private' not in str(errors)
assert inspect(retried.replace(b'\n',b'\r\n'))==errors
for partial in (busy[:-1],timeout[:-1],b'Unmount of /path failed (',b'prefix '+busy):
    assert inspect(tracked+partial)['unmount_error_record_incomplete']
for bad in (b'disk1s1 ',b'disk1 nx_'):
    assert not inspect(tracked.replace(bad,b'r'+bad))['data_unmounted']
for bad in (b'disk3s1 ',b'disk3 nx_'):
    assert inspect(tracked.replace(bad,b'r'+bad))['systemos']=='unknown'
print('PASS unmount errors, EBUSY retries, timeout followed by end, incomplete records and APFS device boundaries')

"""Read the private shutdown capture without printing addresses or arbitrary kernel lines."""
from pathlib import Path
import re
import sys


def init_sigbus(data):
    """Match XNU's complete PID 1 signal reason without returning the message."""
    return bool(re.search(rb'initproc exited -- exit reason namespace 2 subcode 0x0*[aA](?=[ \r\n])',data))


def bootlog_drain(data):
    """A pre-drain snapshot. Only the committed header can show later writes."""
    prefix=b'T733 BootLog: drain '
    if prefix not in data:
        return None
    fields=list(re.finditer(rb'(?m)^'+prefix+rb'rounds=(\d{1,10}) slots=(\d{1,10}) '
                            rb'idle=(\d{1,10}) failed=(\d{1,10})\r?\n',data))
    if data.count(prefix)!=1 or len(fields)!=1:
        return dict(consistent=False)
    rounds,slots,idle,failed=map(int,fields[0].groups())
    if rounds!=slots+failed or max(rounds,idle)>0xffffffff or idle>rounds*29:
        return dict(consistent=False)
    return dict(consistent=True,rounds=rounds,slots=slots,idle=idle,failed=failed,
                skipped_request_bytes=idle*49*4096)


def inspect(data):
    # Keep positions comparable even with mixed USB line endings. The VFS
    # and proc_shutdown markers are standalone printf calls. APFS messages
    # have a variable prefix. Never use the tail of an incomplete line.
    data=data.replace(b'\r\n',b'\n')
    def once(token):
        return data.find(token) if data.count(token)==1 else -1
    def unique(pattern):
        matches=list(re.finditer(pattern,data))
        return matches[0].start() if len(matches)==1 else -1
    def line(token):
        return unique(rb'(?m)^'+re.escape(token)+rb'\n')
    def volume(device,name):
        # APFS normally includes the kernel caller after the volume name.
        return unique(rb'(?<!\S)'+device+rb' unmounting volume '+name+rb'(?:, requested by: [^\n\0]+)?\n')
    def ordered(*points):
        return points[0]>=0 and all(a<b for a,b in zip(points,points[1:]))
    first=line(b'vfs_unmountall(nonsystem) start')
    last=line(b'vfs_unmountall(nonsystem) end')
    data_start=volume(b'disk1s1',b'Data')
    data_end=unique(rb'(?<!\S)disk1 nx_num_vols_mounted is 0\n')
    suspended=line(b'continuing')
    final=line(b'vfs_unmountall(system) start')
    final_end=line(b'vfs_unmountall(system) end')
    system=volume(b'disk3s1',rb'(?:DawnUpdate21H461\.J120J121J207J208)?SystemCryptex')
    system_end=unique(rb'(?<!\S)disk3 nx_num_vols_mounted is 0\n')
    exception=once(b'NativeProcess: exception pid=1 name=launchd ')
    fault=any(x in data for x in (b'panic(cpu',b'T733 PANIC',b'initproc exited',
                                  b'NativeProcess: exception pid=1 name=launchd '))
    phase='unknown'
    if ordered(first,system,last):
        phase='early'
    elif (ordered(first,last,suspended,final,system,system_end) and
          (b'vfs_unmountall(system) end' not in data or system_end<final_end)):
        phase='after-init-suspend'
    dsp=line(b'T733 WLAN PAS op=6 transport=0 rc=0')
    cleanup=line(b'T733 WLAN drain=1 pas=1 rails=1 off=1 detach=1 clean=1')
    ready=line(b'T733 WLAN return_ready=1')
    accepted=line(b'T733 RETURN accepted')
    extra={}
    # A standalone authenticated return can contain the final pin snapshot.
    # A retained ring may have rotated out the argument or the earlier
    # snapshots. Do not infer a complete run from that tail alone.
    if b'T733 BT: ' in data and b'T733 RETURN draining wifi' in data and b't733-build=' not in data:
        import runpy
        read_bt=runpy.run_path(str(Path(__file__).resolve().parents[1]/'bluetooth/bt_history.py'))['inspect']
        try:
            extra['bt_release']=read_bt(data,draining=True)
        except ValueError:
            extra['bt_release']=dict(observation='incomplete_or_inconsistent')
    drain=bootlog_drain(data)
    if drain is not None:
        extra['bootlog_drain']=drain
    if b'T733 shutdown:' in data:
        # The notifier only asks the existing owners to drain. A safe
        # response can also mean that no device was ever claimed. Require
        # the actual PAS and release sequence for an active local stop.
        registration=list(re.finditer(rb'(?m)^T733 shutdown: registered=([01])\n', data))
        events=list(re.finditer(rb'(?m)^T733 shutdown: event=([0-3]) radio=([0-2]) pen_quiet=([01])\n', data))
        ids=[int(m[1]) for m in events]
        registered=bool(int(registration[0][1])) if len(registration)==1 else None
        valid=(len(registration)<=1 and len(registration)+len(events)==data.count(b'T733 shutdown:')
               and ids in ([],[0],[1],[2],[3],[1,2],[1,3])
               and (not registration or not events or
                    (registration[0].start()<events[0].start() and registered==(ids[0]!=0))))
        requested=(valid and events and ids[0] in (0,1) and events[0][2]==b'0')
        local=bool(requested and b'T733 RETURN ' not in data and not fault
                   and ordered(events[0].start(),dsp,cleanup,ready)
                   and data.count(b'T733 WLAN drain=')==data.count(b'T733 WLAN return_ready=')==1
                   and (len(events)==1 or (ready<events[1].start()
                                           and events[1][2]==b'1' and events[1][3]==b'1')))
        extra['shutdown_observer']=dict(
            complete_records=valid, registered=registered,
            events=[dict(stage=('poll','paging_off','power_off','restart')[int(m[1])],
                         radio=('waiting','safe','fault')[int(m[2])],pen_quiet=bool(int(m[3]))) for m in events],
            local_radio_stop_observed=local,
            local_stop_before_unmount=ordered(ready,first) if local and first>=0 else None)
    if b'T733 touch: shutdown ' in data or b'T733 battery: shutdown ' in data:
        # Boot-time observer registration can have rotated out of the ring.
        # A callback or a request is not a worker's completion record.
        def worker(kind,fields):
            prefix=b'T733 '+kind+b': shutdown '
            def records(suffix):
                return list(re.finditer(rb'(?m)^'+prefix+suffix+rb'\n',data))
            observer=records(rb'observer=([01])')
            done=records(b' '.join(field+b'=([01])' for field in fields))
            complete=(len(observer)<=1 and len(done)<=1 and
                      len(observer)+len(done)==data.count(prefix) and
                      (not observer or not done or observer[0].start()<done[0].start()))
            end=done[0].start() if complete and done else -1
            values={k.decode():bool(int(v)) for k,v in zip(fields,done[0].groups())} if end>=0 else None
            return dict(complete_records=complete,
                        registered=bool(int(observer[0][1])) if complete and observer else None,
                        completion=values,
                        before_unmount=ordered(end,first) if end>=0 and first>=0 else None)
        touch=worker(b'touch',(b'masked',b'released'))
        battery=worker(b'battery',(b'irq',b'masked',b'initialized'))
        # Do not call an absent or unregistered IRQ a verified mask.
        values=battery['completion']
        if values and ((values['masked'] and not values['irq']) or
                       (values['irq'] and not values['initialized'])):
            battery.update(complete_records=False,completion=None,before_unmount=None)
        extra['shutdown_workers']=dict(touch=touch,battery=battery)
    # vfs_unmountall prints "end" even after exhausting its EBUSY retries.
    # Count attempts, not distinct volumes. Do not expose any mount paths.
    failures=re.findall(rb'(?m)^Unmount of [^\n\0]+ failed \(([0-9]{1,10})\)\n',data)
    timeouts=len(re.findall(rb'(?m)^Unmounting timed out\n',data))
    incomplete=(data.count(b'Unmount of ')!=len(failures) or
                data.count(b'Unmounting timed out')!=timeouts)
    return dict(panic_or_init_fault=fault,init_sigbus=init_sigbus(data),
                data_unmounted=ordered(first,data_start,data_end,last),
                systemos=phase,
                init_fault_during_systemos_unmount=ordered(system,exception,system_end),
                active_radio_stop_observed=ordered(dsp,cleanup,ready,accepted),
                unmount_failures=len(failures),unmount_busy=failures.count(b'16'),
                unmount_timeouts=timeouts,unmount_error_record_incomplete=incomplete,
                system_pass_ended=ordered(final,final_end),**extra)


if __name__=='__main__':
    if len(sys.argv)!=2 or not re.fullmatch(r'return-[0-9]{16,21}\.raw',sys.argv[1]):
        raise SystemExit('Usage: review_shutdown.py return-TIMESTAMP.raw')
    path=Path(__file__).resolve().parents[2]/'logs'/sys.argv[1]
    if not path.is_file() or path.is_symlink():
        raise SystemExit('Expected a local capture')
    print('Offline evidence only.',*(f'{k}={v}' for k,v in inspect(path.read_bytes()).items()))

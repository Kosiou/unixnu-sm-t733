"""One supervised WPSS boot. No second write or reboot request, no install/erase."""
import hashlib, argparse, fcntl, json, os, re, runpy, subprocess as sp, sys, time
from pathlib import Path
from report08 import check
import ufs_report
from radio_versions import RADIO, TAGS, TAG, board_options
ROOT=Path(__file__).resolve().parents[2]
if not __debug__: raise SystemExit('assertions required')
def ufs_boundary(receipt,cap,previous,data,*,waiting=False):
    if (not isinstance(receipt,dict) or receipt.get('ok') is not True or
        receipt.get('sent')!='ufs' or receipt.get('response_file')!=str(cap)):
        raise ValueError('Wrong UFS command or serial session')
    boundary=receipt.get('offset')
    if type(boundary)!=int or not len(previous)<=boundary<len(data)+int(waiting) or not data.startswith(previous):
        raise ValueError('Serial capture changed or no new data')
    return data[boundary:]

class BusySnapshot(ValueError):
    pass

def reject_busy(data):
    if re.search(rb'NativeUfs: snapshot queue-lock-busy(?=[\r\n\0])',data):
        raise BusySnapshot('UFS snapshot lock busy. No queue data accepted.')

def fresh_ufs(new, tag):
    reject_busy(new)
    version=int(tag[4:])
    if version>=50:
        if not ufs_report.decode(new, version)['healthy']:
            raise ValueError('UFS queue, power or recovery state not ready')
        return
    if ufs_report.PREFIX in new:
        raise ValueError('Unexpected UFS snapshot format')
    # The query has no transaction ID. Require exactly one whole report
    # appended after our request boundary, in the same serial session.
    marker=b'NativeUfs: queue-us='
    if new.count(marker)!=1:raise ValueError('Missing or ambiguous new UFS report')
    expected=(rb'NativeUfs: queue-us=[0-9]+ hardware-us=[0-9]+ admission-timeouts=0 command-timeouts=0 '
              rb'aborted=0 abort-failures=0 lun-resets=0 offline=0 barrier=0 recovering=0 write-error=0 '
              rb'failure-IS=0 failure-DB=0 HCE-after-stop=0(?=[\r\n\0])')
    if not re.search(expected,new):raise ValueError('Incomplete or unhealthy new UFS report')
def wait_ufs(receipt,cap,previous,tag,timeout=8,*,check_capture=None):
    # Read only. Never retry a USB command on a delayed or fragmented reply.
    deadline=time.monotonic()+timeout
    last=previous
    while time.monotonic()<deadline:
        data=cap.read_bytes()
        if not data.startswith(last):raise ValueError('Capture no longer append-only')
        new=ufs_boundary(receipt,cap,previous,data,waiting=True)
        (check_capture or validate)(data,tag)
        reject_busy(new)
        tail=ufs_report.TAIL if int(tag[4:])>=50 else ufs_report.OLD_TAIL
        if re.search(tail + ufs_report.END,new):
            fresh_ufs(new,tag)
            return data
        last=data
        time.sleep(.1)
    raise TimeoutError('No complete UFS response, do not resend')

def request_ufs(cap, previous, tag, *, check_capture=None):
    """Collect a fresh UFS snapshot. A complete lock refusal carries no data."""
    port=Path('/sys/bus/usb/devices/1-2/devnum')
    number=port.read_text()
    audit=check_capture or validate
    for attempt in range(2):
        receipt=json.loads(sp.check_output(['bash','console.sh','ufs'],timeout=6))
        try:
            complete=wait_ufs(receipt,cap,previous,tag,check_capture=audit)
        except BusySnapshot:
            if attempt or int(tag[4:])<55:
                raise
            time.sleep(.25)
            data=cap.read_bytes()
            audit(data,tag)
            if not ufs_report.busy_only(ufs_boundary(receipt,cap,previous,data)):
                raise
            host=json.loads(sp.check_output(['bash','console.sh','host-status'],timeout=6))
            if (not host['connected'] or host['file']!=str(cap) or cap.is_symlink()
                    or max(cap.parent.glob('t733-*.raw'))!=cap or port.read_text()!=number
                    or b'T733 RETURN ' in data):
                raise ValueError('Session changed after UFS busy response')
            print('UFS queue explicitly busy. Taking one independent read-only snapshot.',flush=True)
            previous=data
            continue
        if port.read_text()!=number:
            raise ValueError('USB session changed during UFS observation')
        return receipt,previous,complete
    raise BusySnapshot('UFS snapshot unavailable')

def system_health(data,tag):
    version=int(tag[4:])
    if any(signal in data for signal in (b'panic(cpu',b'T733 PANIC',b'initproc exited',b'persistent store refused',b'Data refused')):
        raise ValueError('Panic or storage refusal')
    option=('t733-wlan','1') if version in RADIO else ('t733-wpss-probe',str(version))
    if (b't733-wpss-probe=' if version in RADIO else b't733-wlan=') in data:raise ValueError('Mixed radio options')
    options=[('t733-build','76b-'+tag),('t733-usb-return','1'),option]
    if version>=46:
        options.extend([('t733-pen','2' if version>=48 else '1'),('t733-blank-boost','1')])
    options.extend(board_options(version))
    for key,expected in options:
        values=re.findall(rb'(?<![a-zA-Z0-9_-])'+key.encode()+rb'=([a-zA-Z0-9_-]*)',data)
        if set(values)!={expected.encode()}:
            raise ValueError('Missing or conflicting boot argument '+key)
    if b'disk1s1 mount-complete volume Data' not in data or not re.search(rb'exec-success pid=[0-9]+ name=SpringBoard',data):
        raise ValueError('Desktop or Data not confirmed')
    if b'reloading after unclean unmount' in data or re.search(rb'(?:write-error|command-timeouts)=[1-9]',data):
        raise ValueError('Storage needs attention')
    counts=re.findall(rb'fs_alloc_count (\d+) != count (\d+)',data)
    if any(int(a)-int(b)!=173 for a,b in counts):raise ValueError('Changed APFS mismatch')
    return version
def validate(data,tag):
    version=system_health(data,tag)
    if version in RADIO:
        from report30 import check as radio
        return dict(survey=radio(data,version=version))
    if version==29:
        from report29 import check as survey
        return dict(survey=survey(data))
    if version==28:
        from report28 import check as survey
        return dict(survey=survey(data))
    if version==27:
        from report27 import check as survey
        return dict(survey=survey(data))
    if version==26:
        from report26 import check as survey
        return dict(survey=survey(data))
    if version==25:
        from report25 import check as survey
        return dict(survey=survey(data))
    if version==24:
        from report24 import check as survey
        return dict(survey=survey(data))
    if version==23:
        from report23 import check as survey
        return dict(survey=survey(data))
    if version==22:
        from report22 import check as survey
        return dict(survey=survey(data))
    if version==21:
        from report21 import check as survey
        return dict(survey=survey(data))
    report=check(data,version)
    if report['bdf']['events']['init']!=1:
        raise ValueError('Board transmitted but firmware init not confirmed')
    return report
def wait_ping(receipt,cap,previous,tag,timeout=5,*,check_capture=None):
    if not isinstance(receipt,dict) or receipt.get('sent')!='ping' or receipt.get('ok') is not True or receipt.get('response_file')!=str(cap):
        raise ValueError('Wrong sync command or session')
    offset=receipt.get('offset')
    if type(offset)!=int or offset<len(previous):
        raise ValueError('Stale sync reply')
    deadline=time.monotonic()+timeout
    while time.monotonic()<deadline:
        data=cap.read_bytes()
        if not data.startswith(previous) or len(data)<offset:
            raise ValueError('Serial capture changed during sync')
        (check_capture or validate)(data,tag)
        new=data[offset:]
        reject_busy(new)
        marker=b'T733 DEBUG: pong T733DBG001'
        if new.count(marker)>1 or any(m in new for m in (*ufs_report.LEGACY,ufs_report.PREFIX)):
            raise ValueError('Ambiguous sync reply')
        if re.search(rb'T733 DEBUG: pong T733DBG001[\r\n\0]',new):
            return data
        previous=data
        time.sleep(.1)
    raise TimeoutError('No passive sync acknowledgement, do not send UFS')

def run(tag, *, diagnose_last=False):
    if tag not in TAGS:raise ValueError('Unsupported build')
    version=int(tag[4:])
    if version>=32 and tag!=TAG:raise ValueError('Older full-driver candidate retired')
    if tag=='wpss31':raise ValueError('WPSS31 superseded before deployment')
    if tag=='wpss30':raise ValueError('WPSS30 retired after unconfirmed shutdown')
    if tag=='wpss28':raise ValueError('WPSS28 retired after TCR2 mismatch')
    if tag=='wpss27':
        raise ValueError('WPSS27 retired after unconfirmed CB10 restoration. Offline analysis only.')
    art=ROOT/'artifacts/twrp-t733-usb-12-2'/tag
    if diagnose_last:
        assert tag in ('wpss23','wpss24')
        if tag=='wpss24':
            assert hashlib.sha256((ROOT/'t733-menu.py').read_bytes()).hexdigest()==runpy.run_path(str(ROOT/'pairing.py'))['pin']('menu_client')
            art=ROOT/'artifacts/t733-menu-hold'
        else:
            art=ROOT/'artifacts/t733-menu-last'
    completed=ROOT/'rebuild76/maintenance/completed-runs.json'
    if completed.exists() and str(art.relative_to(ROOT)) in json.loads(completed.read_text()):
        raise ValueError('One-shot operation already performed')
    logs=ROOT/'logs/t733-console'
    host=runpy.run_path('twrp-usb.py')
    def recovery():
        serial,port=host['target']()
        def shell(*cmd):return host['adb']('-s',serial,'shell',*cmd)
        if version>=22:
            assert host['run'](False,expected_boot=host['MENU_LAST' if diagnose_last or version>=24 else 'MENU_DIAG'])==0
        assert int(shell('cat','/sys/class/power_supply/battery/capacity'))>=30
        temp=int(shell('cat','/sys/class/power_supply/battery/temp'))
        print('Battery temperature',temp/10,flush=True)
        assert 0<temp<400
        return port.name,shell('cat','/proc/sys/kernel/random/boot_id')
    def stage(name,*args):
        with (art/(name+'.log')).open('xb') as log:
            proc=sp.Popen(args,stdout=sp.PIPE,stderr=sp.STDOUT)
            for line in proc.stdout:
                log.write(line);log.flush()
                sys.stdout.buffer.write(line);sys.stdout.buffer.flush()
            status=proc.wait()
            if status==4 and name=='boot' and (diagnose_last or version>=24):
                # Exceptional return. Only ask for the in-memory status. Never
                # arm a boot target, retry a request or leave the menu.
                sp.run(['systemctl','--user','stop','t733-console.service'],check=True)
                stage('last','./t733-menu.py','--wait','8','--usb-port',port,'--last')
            if status:raise SystemExit('STOP '+name)
    assert not (logs/'control.sock').exists() and not (art/'started').exists()
    port,boot=recovery()
    assert port==host['pairing']['usb_port']()
    assert not any((art/(x+'.log')).exists() for x in ('deploy','boot','observe','return','after-live'))
    if diagnose_last:
        assert not (art/'last.log').exists()
        serial,usb=host['target']()
        assert usb.name==port
        # No FAT deployment. Require the previously verified image bytes
        # still on the paired tablet and the new diagnostic menu, once only.
        expected=runpy.run_path(str(ROOT/'pairing.py'))['pin']('wpss23')
        if tag=='wpss24':expected=runpy.run_path(str(ROOT/'pairing.py'))['pin']('wpss24')
        assert (ROOT/'device/build'/tag/'verified').read_text().strip()==expected
        assert host['adb']('-s',serial,'shell','readlink -f /dev/block/by-name/userdata')=='/dev/block/sda34'
        digest=host['adb']('-s',serial,'shell',
            'dd if=/dev/block/sda34 bs=1048576 skip=8948 count=512 status=none | sha256sum',timeout=75)
        assert digest.split()[0]==expected
        stage('before-live',sys.executable,'-B','rebuild76/usb-return02/live.py','--before-write')
        with (art/'started').open('x') as stamp:stamp.write(tag.upper()+' LAST once\n')
    else:
        stage('deploy','bash',art/'run.sh','--deploy-once')
        assert (tag.upper()+'_VERIFIED').encode() in (art/'deploy.log').read_bytes()
    assert recovery()==(port,boot)
    before=set(logs.glob('t733-*.raw'))
    sp.run(['bash','console.sh','start-passive' if version>=22 else 'start'],check=True)
    for _ in range(30):
        if (logs/'control.sock').exists():break
        time.sleep(.1)
    assert (logs/'control.sock').exists()
    stage('boot','./twrp-usb.py','--reboot-system','--boot','test')
    deadline=time.monotonic()+(340 if version in RADIO else 240)
    while not (new:=set(logs.glob('t733-*.raw'))-before):
        if time.monotonic()>=deadline:raise TimeoutError('No new USB capture')
        time.sleep(.25)
    cap,=new
    if version in RADIO:
        stage('observe',sys.executable,'-u','-B','rebuild76/wifi/report30.py',str(int(deadline-time.monotonic())),cap.name,tag[4:])
    else:
        stage('observe',sys.executable,'-B','rebuild76/wifi/observe03.py',str(int(deadline-time.monotonic())),tag,cap.name)
    if set(logs.glob('t733-*.raw'))-before!={cap}:raise ValueError('Serial session changed')
    previous=cap.read_bytes()
    validate(previous,tag)
    if version>=22:
        ping=json.loads(sp.check_output(['bash','console.sh','ping'],timeout=6))
        previous=wait_ping(ping,cap,previous,tag)
    receipt,previous,complete=request_ufs(cap,previous,tag)
    if version in RADIO:
        if set(logs.glob('t733-*.raw'))-before!={cap}:raise ValueError('Changed session')
        data=cap.read_bytes()
        if not data.startswith(complete):raise ValueError('Changed scan capture')
        report=validate(data,tag)
        fresh_ufs(ufs_boundary(receipt,cap,previous,data),tag)
        print('PASS passive scan only',report['survey'],'No association requested. Local selection only.',flush=True)
        if tag==TAG:
            import wifi_status
            print('Read-only network snapshot',wifi_status.query(cap,data,tag,validate),flush=True)
        return
    sp.run(['systemctl','--user','stop','t733-console.service'],check=True)
    if set(logs.glob('t733-*.raw'))-before!={cap}:raise ValueError('Serial session changed')
    data=cap.read_bytes()
    if not data.startswith(complete):raise ValueError("Capture changed after query")
    report=validate(data,tag)
    fresh_ufs(ufs_boundary(receipt,cap,previous,data),tag)
    print('Validated',cap.name,report.get('bdf',report.get('survey')),flush=True)
    stage('return','./t733-return.py','--usb-port',port,'--build',tag,'--recovery')
    newport,newboot=recovery()
    assert port==newport and boot!=newboot
    stage('after-live',sys.executable,'-B','rebuild76/usb-return02/live.py')
    assert (art/'after-live.log').read_bytes().rstrip().endswith(b'value 0')
    print('PASS new recovery instance, cleared restart reason')
if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    choice=parser.add_mutually_exclusive_group(required=True)
    choice.add_argument('--diagnose-last-once',action='store_true',help='WPSS23 with verified LAST menu, no FAT update')
    choice.add_argument('--deploy-once',choices=TAGS)
    choice.add_argument('--diagnose-hold-once',action='store_true',help='WPSS24, host waits for USB hangup, no FAT update')
    args=parser.parse_args()
    os.chdir(ROOT)
    os.umask(0o077)
    with open(__file__,'rb') as lock:
        fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        run(args.deploy_once or ('wpss24' if args.diagnose_hold_once else 'wpss23'),diagnose_last=args.diagnose_last_once or args.diagnose_hold_once)

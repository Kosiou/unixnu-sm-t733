"""One orderly return. The kernel owns the final drain and restart decision."""
from pathlib import Path
import fcntl, json, os, re, subprocess as sp, sys
import cycle, review_stop
from radio_versions import TAG, RADIO

ROOT=cycle.ROOT
ART=ROOT/'artifacts/twrp-t733-usb-12-2'/TAG
LOG=ROOT/'logs/t733-console'


def check(data,tag):
    if tag not in {f'wpss{n}' for n in RADIO if n>=32}:
        raise ValueError('Wrong release')
    r=review_stop.review(data,int(tag[4:]))
    if (int(tag[4:])>=51 and r['outcome']=='inactive' and r['return_ready']
            and r['startup']=='failed' and r['step']=='preflight'):
        return r
    if (int(tag[4:])>=53 and r['outcome']=='no-controller' and r['return_ready']
            and r['startup']=='failed' and r['step']=='before-driver'
            and all(r[k]==1 for k in ('drain','pas','rails','off','detach'))):
        return r
    if (not r['return_ready'] or r['outcome']!='cleanup-reported' or
        any(r[k]!=1 for k in ('drain','pas','rails','off','detach')) or
        not r['error'] or r['startup']!='failed'):
        raise ValueError('Unconfirmed cleanup')
    return r


def serving(data,tag):
    if tag!=TAG or any(data.count(key)!=1 for key in
                      (b't733-build=',b't733-wlan=',b't733-usb-return=')):
        raise ValueError('Expected one boot of the active candidate')
    if b'T733 RETURN ' in data:
        raise ValueError('Return already attempted')
    if len(re.findall(rb'T733 WLAN [^\r\n\0]{1,239}(?=[\r\n\0])',data))!=data.count(b'T733 WLAN '):
        raise ValueError('Incomplete WLAN record')
    report=cycle.validate(data,tag)['survey']
    if report.get('serving') is not True:
        raise ValueError('No verified passive service')
    return report


def orderly(data, tag):
    """Validate the boot and storage independently of the scan parser.

    The owner in AthReturn.c must publish Clean before the return worker
    can accept the request. A missing scan summary cannot stand in for
    either a successful scan or a completed drain.
    """
    if (tag != TAG or int(tag[4:]) < 64 or
            any(data.count(key) != 1 for key in
                (b't733-build=', b't733-wlan=', b't733-usb-return=')) or
            b'T733 RETURN ' in data or b'T733 WLAN return_ready=0' in data or
            b'T733 shutdown: event=' in data or b'T733 DPU surface: fault=' in data):
        raise ValueError('Boot changed, drain failed or shutdown already requested')
    cycle.system_health(data, tag)
    return dict(build=tag, data_mounted=True, desktop_started=True)


def main(name, *, after_scan=False, independent=False):
    if not re.fullmatch(r't733-[0-9]{8}T[0-9]{6}\.[0-9]{6}Z\.raw',name):
        raise ValueError('Invalid capture name')
    cap=LOG/name
    def session():
        assert cap==max(LOG.glob('t733-*.raw')) and cap.is_file() and not cap.is_symlink()
        assert cap.stat().st_mtime_ns>(ART/'deploy.log').stat().st_mtime_ns
        usb=Path('/sys/bus/usb/devices')/cycle.runpy.run_path(str(ROOT/'pairing.py'))['usb_port']()
        assert (usb/'product').read_text().strip()=='T733 Kernel Log and Ethernet'
        return (usb/'devnum').read_text()
    def query(cmd):
        return json.loads(sp.check_output(['bash','console.sh',cmd],timeout=6))
    def connected():
        status=query('host-status')
        if status.get('connected') is not True or status.get('file') != str(cap) or session()!=device:
            raise ValueError('Lost live capture or USB session')
    assert (ART/'started').is_file() and (ART/'observe.log').exists()
    assert (TAG.upper()+'_VERIFIED').encode() in (ART/'deploy.log').read_bytes().splitlines()
    assert (ART/'boot.log').is_file() and not (ART/'return.log').exists()
    sp.run(['sha256sum','--quiet','-c',ART/'checks'],check=True)
    device=session()
    connected()
    before=cap.read_bytes()
    validate=orderly if independent else serving if after_scan else check
    result=validate(before,TAG)
    print('Boot confirmed, kernel will drain the radio' if independent else
          'Service confirmed, requesting orderly stop' if after_scan else
          'Startup failed, hardware released',result,flush=True)
    # A read-only ping or queue-lock refusal is not a restart attempt.
    # Keep the process lock throughout. Reserve the one-shot log before
    # changing the collector or opening the exclusive control endpoint.
    previous=cycle.wait_ping(query('ping'),cap,before,TAG,check_capture=validate)
    assert session()==device
    receipt,previous,complete=cycle.request_ufs(cap,previous,TAG,check_capture=validate)
    connected()
    with (ART/'return.log').open('xb') as log:
        sp.run(['systemctl','--user','stop','t733-console.service'],check=True)
        data=cap.read_bytes()
        assert session()==device and data.startswith(complete) and validate(data,TAG)==result
        cycle.fresh_ufs(cycle.ufs_boundary(receipt,cap,previous,data),TAG)
        desktop=['--desktop-capture',name,device.strip()]
        sp.run(['./t733-return.py','--usb-port',usb.name,'--build',TAG,*desktop,'--recovery'],
               check=True,stdout=log,stderr=sp.STDOUT)
    live=sp.check_output([sys.executable,'-B','rebuild76/usb-return02/live.py'])
    assert live.rstrip().endswith(b'value 0')
    with (ART/'after-live.log').open('xb') as log:
        log.write(live)
    print('Recovered to paired TWRP. No retry.',
          'Scan outcome recorded separately.' if independent else
          'Passive service ended.' if after_scan else 'No scan success.')


if __name__=='__main__':
    if not __debug__ or len(sys.argv)!=3 or sys.argv[1] not in (
            '--recover-once','--after-scan-once','--orderly-once'):
        raise SystemExit('Expected one return mode and session basename')
    os.umask(0o077)
    os.chdir(ROOT)
    with open(cycle.__file__,'rb') as lock:
        fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        main(sys.argv[2],after_scan=sys.argv[1]=='--after-scan-once',
             independent=sys.argv[1]=='--orderly-once')

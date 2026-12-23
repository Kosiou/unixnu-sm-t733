"""One-shot read-only recovery log capture. No boot commands or device writes."""
import fcntl,os,runpy,sys,time
from contextlib import ExitStack
from pathlib import Path
if not __debug__:
    raise SystemExit('assertions required')
os.umask(0o077)
root=Path(__file__).resolve().parents[2]
os.chdir(root)
t=runpy.run_path('twrp-usb.py')
port=t['USB']/t['pairing']['usb_port']()
def wait():
    deadline=time.monotonic()+12*3600
    seen=None
    while time.monotonic()<deadline:
        current=t['usb_id'](port)
        if current=='18d1:d001':
            if seen is None:seen=time.monotonic()
            if time.monotonic()-seen>100:raise SystemExit('Recovery not ready')
            devices=t['adb']('devices').splitlines()[1:]
            if any(row.split()[1:2]==['recovery'] for row in devices):
                serial,usb=t['target']()
                if usb!=port:raise SystemExit('Unexpected USB port')
                page=t['adb']('-s',serial,'shell',"grep 'I:Set page:' /tmp/recovery.log | tail -1")
                if page in ("I:Set page: 'main2'","I:Set page: 'main'"):
                    time.sleep(2)
                    return serial
        elif seen is not None:
            raise SystemExit('Disconnected before capture')
        time.sleep(2)
    raise SystemExit('Expired without a paired recovery')
def main():
    serial=wait()
    with ExitStack() as stack:
        art=t['ART']
        for p in [Path('twrp-usb.py'), *sorted(art.glob('wpss[0-9]*/lock')), *sorted(art.glob('usbreturn[0-9]*/lock'))]:
            f=stack.enter_context(p.open('rb'))
            fcntl.flock(f,fcntl.LOCK_EX|fcntl.LOCK_NB)
        if t['target']()!=(serial,port):raise SystemExit('Target changed')
        t['run'](False)
        sys.path.insert(0,str(Path(__file__).resolve().parent))
        runpy.run_path('rebuild76/wifi/last-boot.py',run_name='__main__')
if __name__=='__main__':main()

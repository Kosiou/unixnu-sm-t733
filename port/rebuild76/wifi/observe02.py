"""Read only WPSS02 marker lines from a fresh USB capture, ignoring private content."""
from pathlib import Path
import re,time,sys
root=Path(__file__).resolve().parents[2]
logs=root/'logs/t733-console'
after=(root/'device/build/wpss02/verified').stat().st_mtime
timeout=time.monotonic()+int(sys.argv[1] if len(sys.argv)>1 else 120)
seen=set()
while time.monotonic() < timeout:
    f=max(logs.glob('t733-*.raw'),key=lambda p:p.name,default=None)
    if f is None or f.stat().st_mtime<after:
        time.sleep(2)
        continue
    data=f.read_bytes()
    if b'T733 WPSS02' not in data and b't733-wpss-probe=2' not in data and b'panic(cpu' not in data:
        time.sleep(2)
        continue
    for m in re.finditer(rb'T733 WPSS(?:02)? [A-Za-z0-9 =,/_-]{1,160}(?=[\r\n\0])|disk1 checkpoint search: largest xid [0-9]+, best xid [0-9]+|disk1s1 mount-complete volume Data|exec-success pid=[0-9]+ name=SpringBoard|persistent store refused|Data refused|panic\(cpu',data):
        if m.group() not in seen:
            print(m.group().decode('ascii'),flush=True)
            seen.add(m.group())
    if any(k in data for k in [b'panic(cpu',b'persistent store refused',b'Data refused']):
        sys.exit(2)
    if b'T733 WPSS02' in data and b'disk1s1 mount-complete volume Data' in data and re.search(rb'exec-success pid=[0-9]+ name=SpringBoard',data):
        print('SpringBoard started',f.name)
        sys.exit(0)
    time.sleep(2)
sys.exit('Timed out waiting for WPSS02 and SpringBoard')

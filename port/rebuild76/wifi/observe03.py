"""Read only WPSS03 to WPSS29 marker lines from a fresh USB capture, ignoring private content."""
from pathlib import Path
import re,time,sys
root=Path(__file__).resolve().parents[2]
logs=root/'logs/t733-console'
version = sys.argv[2] if len(sys.argv)>2 else 'wpss03'
if version not in ('wpss03','wpss04','wpss05','wpss06','wpss07','wpss08','wpss09','wpss10','wpss11','wpss12','wpss13','wpss14','wpss15','wpss16','wpss17','wpss18','wpss19','wpss20','wpss21','wpss22','wpss23','wpss24','wpss25','wpss26','wpss27','wpss28','wpss29'):
    sys.exit('usage: observe03.py seconds [wpss03|wpss04|wpss05|wpss06|wpss07|wpss08|wpss09|wpss10|wpss11|wpss12|wpss13|wpss14|wpss15|wpss16|wpss17|wpss18|wpss19|wpss20|wpss21|wpss22|wpss23|wpss24|wpss25|wpss26|wpss27|wpss28|wpss29]')
marker=b'T733 '+version.upper().encode('ascii')+b' '
probe=b't733-wpss-probe='+str(int(version[-2:])).encode('ascii')
after=(root/'device/build'/version/'verified').stat().st_mtime
timeout=time.monotonic()+int(sys.argv[1] if len(sys.argv)>1 else 120)
expected=sys.argv[3] if len(sys.argv)>3 else None
if expected and not re.fullmatch(r't733-[0-9]{8}T[0-9]{6}\.[0-9]{6}Z\.raw',expected):
    sys.exit('Invalid capture name')
seen=set()
pas_since=None
power_since=None
while time.monotonic() < timeout:
    if version in ('wpss08','wpss09','wpss10','wpss11','wpss12','wpss13','wpss17','wpss18','wpss19','wpss20'):
        if pas_since is not None and time.monotonic()-pas_since>12:
            sys.exit(f'Missing {version.upper()} shutdown confirmation after PAS')
        if power_since is not None and time.monotonic()-power_since>18:
            sys.exit(f'Missing {version.upper()} power cleanup confirmation')
    f=max(logs.glob('t733-*.raw'),key=lambda p:p.name,default=None)
    if expected and (f is None or f.name!=expected):
        sys.exit('Capture session changed')
    if f is None or f.stat().st_mtime<after:
        time.sleep(2)
        continue
    data=f.read_bytes()
    if expected and any(k in data for k in (b'panic(cpu',b'persistent store refused',b'Data refused')):
        sys.exit(2)
    if marker not in data and probe not in data and b'T733 build: 76b-'+version.encode() not in data:
        time.sleep(2)
        continue
    for m in re.finditer(re.escape(marker)+rb'[A-Za-z0-9 =,/_-]{1,160}(?=[\r\n\0])|disk1 checkpoint search: largest xid [0-9]+, best xid [0-9]+|disk1s1 mount-complete volume Data|exec-success pid=[0-9]+ name=SpringBoard|persistent store refused|Data refused|panic\(cpu',data):
        if m.group() not in seen:
            print(m.group().decode('ascii'),flush=True)
            seen.add(m.group())
    if any(k in data for k in [b'panic(cpu',b'persistent store refused',b'Data refused']):
        sys.exit(2)
    if version in ('wpss22','wpss23','wpss24','wpss25','wpss26','wpss27','wpss28','wpss29'):
        # The observer has no PAS or standalone startup thread. It reports
        # once, after DTR, and can precede or follow the desktop marker.
        if re.search(marker+rb'[^\r\n\0]*(?=[\r\n\0])',data):
            if version=='wpss29':
                from report29 import check as routes
                if routes(data,waiting=True) is None:
                    time.sleep(1)
                    continue
            elif version=='wpss28':
                from report28 import check as routes
                if routes(data,waiting=True) is None:
                    time.sleep(1)
                    continue
            elif version=='wpss27':
                from report27 import check as routes
            elif version=='wpss26':
                from report26 import check as routes
                if routes(data,waiting=True) is None:
                    time.sleep(1)
                    continue
            elif version=='wpss25':
                from report25 import check as routes
            elif version=='wpss24':
                from report24 import check as routes
            elif version=='wpss23':
                from report23 import check as routes
            else:
                from report22 import check as routes
            routes(data)
            boot_args=all(re.search(rb'(?<![a-zA-Z0-9_-])'+k+rb'=[a-zA-Z0-9_-]+(?=[ \r\n\0])',data)
                          for k in (b't733-build',b't733-usb-return',b't733-wpss-probe'))
            if boot_args and b'disk1s1 mount-complete volume Data' in data and re.search(rb'exec-success pid=[0-9]+ name=SpringBoard\b',data):
                from cycle import validate
                print(validate(data,version)['survey'])
                sys.exit(0)
        time.sleep(2)
        continue
    if version in ('wpss08','wpss09','wpss10','wpss11','wpss12','wpss13','wpss17','wpss18','wpss19','wpss20'):
        if marker+b'safe=0' in data or re.search(marker+rb'SCM [^\r\n\0]* pending=1',data):
            sys.exit(f'{version.upper()} shutdown or power recovery not confirmed, check the tablet immediately')
        if marker+b'safe=1' in data or marker+b'done=0 preflight' in data:
            pas_since=power_since=None
        else:
            if marker+b'power=1' in data and power_since is None: power_since=time.monotonic()
            if marker+b'PAS begin=' in data and pas_since is None: pas_since=time.monotonic()
        if re.search(marker+rb'done=1[\r\n\0]',data):
            from report08 import check
            check(data,int(version[-2:]))
    if version=='wpss16':
        if marker+b'done=0' in data:sys.exit('WPSS16 stopped, check cleanup')
        if marker+b'done=1' in data:
            from report16 import check
            check(data)
    if version=='wpss15':
        if marker+b'done=0' in data:sys.exit('WPSS15 stopped, inspect cleanup and do not retry')
        if marker+b'done=1' in data:
            from report15 import check
            check(data)
    if version=='wpss14' and marker+b'done=3 gpu=1' in data:
        from report14 import check
        check(data)
    if version=='wpss07':
        if marker+b'safe=0' in data or marker+b'safe=1 raised_request=1 restored=0' in data:
            sys.exit('WPSS07 incomplete or unsafe, inspect the last transaction now')
        if re.search(rb'T733 WPSS07 done=1[\r\n\0]',data):
            from report07 import check
            check(data)
    if version=='wpss06':
        if marker+b'result=' in data:
            if marker+b'cleaned=0' in data or marker+b'result=timeout' in data:
                sys.exit('WPSS06 cleanup or completion not confirmed. Check the transaction before continuing.')
        if re.search(rb'T733 WPSS06 done=1[\r\n\0]',data):
            from report06 import check
            check(data)
    finished=re.search(marker+rb'(?:done=[0-9]+(?: [^\r\n\0]*)?|phase=[^\r\n\0]*|IOBSD unavailable|worker unavailable)(?=[\r\n\0])',data)
    if finished and b'disk1s1 mount-complete volume Data' in data and re.search(rb'exec-success pid=[0-9]+ name=SpringBoard',data):
        if version=='wpss21':
            from report21 import check as survey
            print(survey(data))
        if version=='wpss14' and marker+b'done=3 gpu=1' not in data:
            sys.exit('Incomplete WPSS14 snapshot')
        if version=='wpss16' and marker+b'done=1' not in data:
            sys.exit('Incomplete WPSS16 comparison')
        if version=='wpss15' and marker+b'done=1' not in data:
            sys.exit('Incomplete WPSS15 read')
        print('SpringBoard started',f.name)
        if version in ('wpss08','wpss09','wpss10','wpss11','wpss12','wpss13','wpss17','wpss18','wpss19','wpss20') and not re.search(marker+rb'done=1[\r\n\0]',data):
            sys.exit('Desktop started, wireless test did not complete')
        sys.exit(0)
    time.sleep(2)
sys.exit(f'Timed out waiting for {version} and SpringBoard')

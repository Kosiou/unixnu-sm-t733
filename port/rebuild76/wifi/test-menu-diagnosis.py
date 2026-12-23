"""Simulate the exceptional USB boot path. Never open real devices."""
import cycle
from unittest.mock import patch
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import io
from contextlib import redirect_stdout
if not __debug__:raise SystemExit('assertions required')
for tag,menu,digest in (
    ('wpss23','t733-menu-last','a'*64),
    ('wpss24','t733-menu-hold','b'*64)):
    for variant in ('return','stale','different','lost'):
        with TemporaryDirectory() as d,redirect_stdout(io.StringIO()):
            root=Path(d)
            art=root/'artifacts'/menu
            art.mkdir(parents=True)
            logs=root/'logs/t733-console'
            logs.mkdir(parents=True)
            stamp=root/'device/build'/tag/'verified'
            stamp.parent.mkdir(parents=True)
            stamp.write_text(digest)
            commands=[]
            if tag=='wpss24':(root/'t733-menu.py').write_bytes((cycle.ROOT/'t733-menu.py').read_bytes())
            def adb(*args,**kwargs):
                return {'cat /proc/sys/kernel/random/boot_id':'id',
                        'cat /sys/class/power_supply/battery/capacity':'90',
                        'cat /sys/class/power_supply/battery/temp':'235',
                        'readlink -f /dev/block/by-name/userdata':'/dev/block/sda34',
                        'dd if=/dev/block/sda34 bs=1048576 skip=8948 count=512 status=none | sha256sum':
                        ('wrong' if variant=='stale' else digest)}[' '.join(args[3:])]
            def fake_pin(name):
                if name == 'menu_client':
                    return cycle.hashlib.sha256((root/'t733-menu.py').read_bytes()).hexdigest()
                return digest
            host=dict(pin=fake_pin,pairing={'usb_port':lambda:'1-2'},MENU_LAST='new',MENU_DIAG='old',target=lambda:('paired',Path('1-2')),adb=adb,
                      run=lambda write,expected_boot: int(write or expected_boot!='new' or variant=='different'))
            def service(args,check):
                sock=logs/'control.sock'
                if args==['bash','console.sh','start-passive']:sock.touch()
                elif args==['systemctl','--user','stop','t733-console.service']:sock.unlink()
                else:raise AssertionError(args)
            def launch(args,**kw):
                commands.append(list(args))
                rc=(2 if variant=='lost' else 4) if '--boot' in args else 0
                return SimpleNamespace(stdout=(),wait=lambda:rc)
            with patch.object(cycle,'ROOT',root),patch.object(cycle.runpy,'run_path',return_value=host),\
                 patch.object(cycle.sp,'run',service),patch.object(cycle.sp,'Popen',launch):
                try:cycle.run(tag,diagnose_last=True)
                except AssertionError:assert variant in ('different','stale')
                except SystemExit as exc:assert str(exc)=='STOP boot'
                else:raise AssertionError('unexpected success')
                if variant in ('different','stale'):
                    assert not commands and not (art/'started').exists()
                    continue
                assert commands[0][2:]==['rebuild76/usb-return02/live.py','--before-write'],commands
                assert commands[1]==['./twrp-usb.py','--reboot-system','--boot','test']
                if variant=='return':
                    assert commands[2:]==[['./t733-menu.py','--wait','8','--usb-port','1-2','--last']]
                else:assert len(commands)==2
                count=len(commands)
                try:cycle.run(tag,diagnose_last=True)
                except AssertionError:pass
                else:raise AssertionError('repeat was permitted')
                assert len(commands)==count
print('PASS diagnostic one-shot, stale FAT and BOOT refusals, LAST-only on menu return, no retry')

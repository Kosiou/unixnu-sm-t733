"""Generate a version-pinned one-shot installer. This command never accesses USB."""
import hashlib, json, os, runpy, subprocess as sp, sys
from pathlib import Path
from radio_versions import TAG, PREVIOUS
if not __debug__ or sys.argv[1:] != [TAG]:
    raise SystemExit(f'usage: auto-kit.py {TAG} (older builds retired)')
os.umask(0o077)
assert Path.cwd()==Path(__file__).resolve().parents[2]
def sha(p):
    with p.open('rb') as f: return hashlib.file_digest(f,'sha256').hexdigest()
art=Path('artifacts/twrp-t733-usb-12-2')
base=Path('rebuild76/usb-return02/templates')
private=runpy.run_path('pairing.py')
pin=private['pin']
assert sp.check_output(['git','status','--porcelain','--ignore-submodules=none'])==b''
assert sp.check_output(['git','rev-parse','HEAD'],text=True).strip()==json.loads(
    (Path('device/build')/TAG/'logs/inputs.json').read_text())['main']
for name in ('xr02','stage.sh','readback.sh','run.sh'):
    path=base/(name+'.in')
    assert path.read_bytes()==sp.check_output(['git','show','HEAD:port/'+str(path)])
assert sha(art/'recovery.img')==pin('recovery')
assert sha(Path('t733-menu.py'))==pin('menu_client')
original='@CANDIDATE@'
older='@PREVIOUS@'
old_boot='@menu_v1@'
tag=sys.argv[1]
old_tag=PREVIOUS
before=pin(old_tag)
boot=Path('artifacts/t733-menu-last/boot.img')
assert sha(boot)==pin('menu_last')
sp.run([sys.executable,'-B','rebuild76/wifi/dual.py','--verify-existing',tag],check=True)
# The previous image is read from the tablet into RAM and checked against
# the installed digest before any write. No archived FAT is used for restore.
prev=Path('device/build')/old_tag/'verified'
assert prev.is_file() and not prev.is_symlink() and prev.read_text().strip()==before
script='xw'+tag[4:]
out=Path('device/build')/tag
dest=art/tag
assert str(dest) not in json.loads(Path('rebuild76/maintenance/completed-runs.json').read_text())
assert not (dest/'started').exists()
after=(out/'verified').read_text().strip()
assert after==pin(tag)
assert after==sha(out/'dual.img') and before!=after
assert (out/'dual.img').stat().st_size==512*1024**2
dest.mkdir(exist_ok=False)
files=[]
guard=runpy.run_path('twrp-usb.py')['UNMOUNTED']
for name in ('xr02','stage.sh','readback.sh','run.sh'):
    s=(base/(name+'.in')).read_text()
    if name=='xr02':
        # The authenticated template predates dynamically assigned sda34
        # minors. Replace only its mount check, retaining all three calls.
        assert s.count('unmounted() {\n')==s.count('check_header() {\n')==1
        start=s.index('unmounted() {\n')
        end=s.index('check_header() {\n',start)
        assert '259:18|253:4' in s[start:end] and s[start:end].endswith('}\n')
        s=s[:start]+guard+s[end:]
    for a,b in [(original,after),(older,before),('usbreturn02',tag),('USBRETURN02',tag.upper()),
                ('USBRETURN01',old_tag.upper()),('prevreturn01','prev'+old_tag),('xr02',script)]:
        s=s.replace(a,b)
    s=s.replace(old_boot,sha(boot)).replace('artifacts/t733-menu-usb/boot.img',str(boot))
    s=s.replace('["run"](False)', '["run"](False,expected_boot="'+sha(boot)+'")')
    if name in ('xr02','readback.sh','run.sh'):
        assert sha(boot) in s and old_boot not in s
    for k in ('device','recovery','header','system'):
        s=s.replace('@'+k+'@',pin(k))
    import re
    assert not re.search(r'@[a-zA-Z0-9_]+@',s)
    path=dest/(script if name=='xr02' else name)
    path.write_text(s)
    sp.run(['sh' if name=='xr02' else 'bash','-n',path],check=True)
    files.append(path)
body=files[0].read_text()
assert guard in body and '259:18' not in body and '253:4' not in body
assert sum(line.strip()=='unmounted' for line in body.splitlines())==3
assert body.count(' of=')==1 and 'of="$u" bs=1048576 seek=8948 count=512 conv=notrunc,fsync' in body
assert 'readfat > prev'+old_tag+'\nverify "$before" prev'+old_tag in body
assert 'writefat prev'+old_tag+' "$before"' in body
assert 'before='+before in body and 'after='+after in body and 'u=/dev/block/sda34\n' in body
assert 'mark '+tag.upper()+'_OK' in body and 'mark '+old_tag.upper()+'_RESTORED' in body
files.extend([Path('rebuild76/usb-return02/live.py'),boot,art/'recovery.img',prev,out/'dual.img'])
files.extend([Path('rebuild76/wifi/report30.py'),Path('rebuild76/wifi/radio_build.py'),Path('t733-return.py')])
files.extend([Path('t733-menu.py'),Path('rebuild76/wifi/report25.py'),Path('rebuild76/wifi/cycle.py')])
files += [Path('pairing.py'),private['PRIVATE']/'pairing.json',Path('twrp-usb.py'),Path('console.sh'),Path('device/tools/t733-usb-console.py'),out/'verified']
files += [Path('rebuild76/wifi')/n for n in ('review_stop.py','return_after_stop.py',
          'radio_versions.py','dual.py','auto-kit.py','report08.py','wifi_status.py','ufs_report.py')]
files += [Path('rebuild76/pen')/n for n in ('pen_board.py','PenPins.inc')]
with (dest/'checks').open('w') as f:
    sp.run(['sha256sum',*files],stdout=f,check=True)
sp.run(['bash',dest/'run.sh'],check=True)

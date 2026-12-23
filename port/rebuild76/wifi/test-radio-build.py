"""Exercise the real isolated board transformation and paired ADT without USB."""
from radio_build import *
import tempfile,os,sys
from wlan_adt import paired_tree
from reserve_context import assembled_usb,storage
if not __debug__:raise SystemExit('Assertions required')
os.umask(0o077)
with tempfile.TemporaryDirectory(dir=root/'device/build') as tmp:
    out=Path(tmp)
    dest=out/'board'
    (dest/'configs').mkdir(parents=True)
    sp.run([sys.executable,'-B',here.parent/'usb-return02/prepare.py',dest],check=True,cwd=root)
    u=dest/'drivers/NativeUsbDebug/native_usb_debug.c'
    usb=assembled_usb(u.read_text())
    v=dest/'drivers/NativeUfs/SmmuTakeover.h'
    ufs=storage(v.read_text())
    assemble(dest)
    assert u.read_text()==usb and v.read_text()==ufs
    for h in usb_headers:assert (u.parent/h).read_bytes()==(here/h).read_bytes()
    assert (out/'libWifiBoard.a').is_file() and (out/'libWifiCore.a').is_file()
    assert 't733-wpss-probe=' not in (dest/'board.toml').read_text()
    raw=sp.check_output(['mtype','-i',root/'device/build/releases/system-t733-76b-linux-02/payload.img',
                         '::/EFI/UniXNU/Payloads/kernel.macho.adt'])
    assert len(paired_tree(raw))>len(raw)
    print('PASS private board, radio archives and paired WLAN tree with original payload')

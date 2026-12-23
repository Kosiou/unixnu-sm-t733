"""Exercise 76b radio tree composition in RAM. No use of paired station identity."""
import os,stat,struct,tempfile,subprocess as sp
from pathlib import Path
from unittest.mock import patch
import wlan_adt as w
if not __debug__:raise SystemExit('assertions required')
def deny(fn,*args):
    try:fn(*args)
    except (ValueError,OSError):return
    raise AssertionError('unexpected tree acceptance')
def tree(image,name):
    return sp.check_output(['mtype','-i',image,'::/EFI/UniXNU/Payloads/'+name+'.macho.adt'])
stock=tree(w.ROOT/'device/build/releases/system-t733-76b-linux-02/payload.img','kernel')
img=w.ROOT/'device/build/wpss22/dual.img'
if img.exists():
    assert tree(img,'kernel')==stock
    assert w.WLAN not in w.parse(tree(img,'wpss'))
source=w.parse(stock)
mac=bytes([2,0,0,0,0,1])
assert w.WLAN not in source
with tempfile.TemporaryDirectory() as tmp,patch.object(w,'DEST',Path(tmp)):
    deny(w.paired_tree,stock)
    p=Path(tmp)/'station.bin'
    with p.open('xb') as f:
        os.fchmod(f.fileno(),0o600)
        f.write(mac)
    enriched=w.paired_tree(stock)
    p.chmod(0o644)
    deny(w.paired_tree,stock)
    p.chmod(0o600)
    sibling=p.with_suffix('.ref')
    os.link(p,sibling)
    deny(w.paired_tree,stock)
    p.unlink()
    p.symlink_to(sibling)
    deny(w.paired_tree,stock)
result=w.parse(enriched)
assert result[w.WLAN][0][b'local-mac-address']==mac
assert len(result)==len(source)+1
_,start,count,end=source[w.BUS]
assert result[w.WLAN][1]==end and result[w.BUS][2]==count+1
assert enriched[:start+4]+struct.pack('<I',count)+enriched[start+8:end]+enriched[result[w.WLAN][3]:]==stock
for address in (b'',bytes(6),mac[1:],mac+b'0',b'\x01'+mac[1:]):deny(w._extend,stock,address)
for b in (stock[:7],stock[:-1],stock+b'\0'*4,enriched,stock.replace(b'gts7fewifi',b'gts7fe0000'),
          stock.replace(b'ufshc\0',b'wrong\0'),stock.replace(b'mdss\0',b'wlan\0')):
    deny(w._extend,b,mac)
print('PASS paired-only WLAN ADT, 76b preserved byte-for-byte after removal, bad identities and trees rejected')

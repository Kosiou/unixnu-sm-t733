import os,sys,struct,json,tarfile,tomllib
from pathlib import Path as P
from hashlib import sha256,file_digest
assert __debug__
out=P(sys.argv[1])
a=out/'work/gts7fewifi-unixnu-76b-T733XXS9DYF1-TWRP.tar'
r=P('device/build/releases/system-t733-76b-linux-02')
root=P(os.environ["T733_USERDATA_ROOT"]).with_suffix(".json")
manifest=json.loads(root.read_text())
layout=tomllib.loads(P('device/package/data-layout.toml').read_text())
geo=layout['userdata']
p=layout['persistent_data']
board=tomllib.loads(P('device/board.toml').read_text())['userdata']
assert board['first_lba']*4096==19531776*512
assert geo['partition_bytes']==(board['last_lba']-board['first_lba']+1)*4096==229267416*512
assert geo['image_bytes']<p['offset'] and p['offset']+p['bytes']==p['end']==geo['partition_bytes']-1024**3
assert p['bytes']==96*1024**3+p['header_bytes']+p['bitmap_bytes']
def digest(f):
 with f.open('rb') as h:return file_digest(h,'sha256').hexdigest()
def verify_sparse(f):
 H=struct.unpack('<IHHHHIIII',f.read(28))
 assert H[:6]==(0xed26ff3a,1,0,28,12,4096) and H[6]*4096==geo['image_bytes']
 pos=0
 win=manifest['windows']+[dict(name='FAT',offset=geo['fat_offset'],size=geo['fat_bytes'],sha256=digest(r/'payload.img'))]
 sums=[sha256() for x in win]
 full=sha256()
 with (a.parent/'userdata.img').open('rb') as raw:
  for idx in range(H[7]):
   kind,res,n,size=struct.unpack('<HHII',f.read(12))
   assert res==0 and 0<n<=256
   if kind==0xcac1:
    assert size==12+n*4096
    b=f.read(n*4096)
   else:
    assert kind==0xcac2 and size==16
    b=f.read(4)*(n*1024)
   assert len(b)==n*4096 and b==raw.read(len(b)),idx
   if not idx:
    assert b[:8]==b'SHNGROOT' and sha256(b[:4064]).digest()==b[4064:4096]
    assert struct.unpack_from('<IIQ',b,8)==(1,2,geo['image_bytes'])
    for j,x in enumerate(win[:2]):
     name,start,length=struct.unpack_from('<32sQQ',b,24+128*j)
     assert (name.rstrip(bytes(1)).decode(),start,length)==(x['name'],x['offset'],x['size'])
   full.update(b)
   for x,s in zip(win,sums):
    lo=max(pos,x['offset']);hi=min(pos+len(b),x['offset']+x['size'])
    if lo<hi:s.update(b[lo-pos:hi-pos])
   pos+=len(b)
   if idx%2048==0:print('Expanded and compared',pos)
  assert not f.read(1) and not raw.read(1) and pos==geo['image_bytes']
 for x,s in zip(win,sums):
  assert s.hexdigest()==x['sha256'],x['name']
  print(x['name'],'OK')
 return dict(expanded=pos,expanded_sha256=full.hexdigest(),chunks=H[7],regions=win)
with tarfile.open(a,'r:') as t:
 assert t.getnames()==['userdata.img','boot.img','recovery.img'] and all(x.isfile() for x in t)
 info=verify_sparse(t.extractfile('userdata.img'))
 import runpy
 pin=runpy.run_path("pairing.py")["pin"]
 for key,expected in [("boot.img",pin("original_boot")),("recovery.img",pin("stock_recovery"))]:
  with t.extractfile(key) as f:assert file_digest(f,'sha256').hexdigest()==expected
  print(key,'OK')
  info[key]=expected
 info['members']={x.name:x.size for x in t}
with a.open('rb') as f:
 os.fsync(f.fileno())
 f.seek(-1024,2)
 assert f.read()==bytes(1024)
info.update(archive=a.name,archive_bytes=a.stat().st_size,sha256=digest(a),tested_on_device=False)
print(info['archive_bytes'],info['sha256'])
assert not (out/a.name).exists()
a.rename(out/a.name)
(out/'verification.json').write_text(json.dumps(info,indent=2)+'\n')
(out/'SHA256SUMS').write_text(info['sha256']+'  '+a.name+'\n')

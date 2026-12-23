"""Fresh APFS scratch disk for this tablet. Imports only iPadOS distribution files."""
import argparse
from pathlib import Path
import importlib.util, os,sys,stat,tarfile,hashlib,json,subprocess as sp,tempfile,struct
if not __debug__:sys.exit('Enable assertions')
os.umask(0o077)
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--output',type=Path,required=True,help='New directory for a fresh install only')
out=parser.parse_args().output.absolute()
if out.exists() or out.is_symlink():
 parser.error('Refusing to overwrite an existing path. Use a new candidate directory.')
os.chdir(Path(__file__).resolve().parents[1])
def mod(name,path):
 spec=importlib.util.spec_from_file_location(name,path)
 m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m);return m
m=mod('seed','linux-data/fajita/scripts/make-data-seed-linux.py')
packer=mod('packed','core/drivers/DarwinBoot/Test/packed_ramdisk.py')
meta=json.loads(Path("private/data-linux.json").read_text())
tool=Path('linux-data/apfsprogs')
pack=struct.pack
B=m.BLOCK
assert meta['logical_bytes']==96*1024**3 and B==4096
old_catalog=m.catalog_records
dirs={};files={};links={};attrs={}
with tarfile.open('inputs/76b/21H461-initial-var.tar') as t:
 for ent in t:
  p=ent.name.removeprefix('private/var/')
  assert ent.name=='private/var/'+p and p.isascii() and '..' not in p.split('/') and p not in attrs
  attrs[p]=(ent.uid,ent.gid,ent.mode)
  if ent.isdir():dirs[p]=True
  elif ent.isfile():files[p]=t.extractfile(ent).read()
  else:
   assert ent.issym() and p=='db/timezone/localtime'
   links[p]=ent.linkname.encode()+b'\0'
assert (len(dirs),len(files),len(links))==(165,39,1)
for p,uid,gid,mode in [('keybags',0,0,0o755),('mobile/tmp',501,501,0o755),('tmp',0,0,0o1777),('run',0,1,0o775)]:
 dirs[p]=True;attrs.setdefault(p,(uid,gid,mode))
assert attrs['tmp'][2]==0o1777
entries=[(p,*attrs[p]) for p in sorted(attrs)]
def recs(entries,stamp):
 base,inos=old_catalog(entries,stamp)
 path_of={ino:p for p,ino in inos.items() if p in files or p in links}
 rows=[]
 for k,v in base:
  ident=m.u64(k,0);typ=ident>>60
  ino=ident&m.OBJ_ID_MASK if typ==3 else m.u64(v,0)
  if ino not in path_of:
   rows.append((k,v));continue
  p=path_of[ino]
  if typ==9:
   rows.append((k,pack('<QQH',ino,stamp,10 if p in links else 8)));continue
  assert typ==3
  v=bytearray(v)
  struct.pack_into('<i',v,56,1)
  struct.pack_into('<H',v,80,attrs[p][2]|(stat.S_IFLNK if p in links else stat.S_IFREG))
  if p in links:
   name=b'com.apple.fs.symlink\0'
   rows.append((pack('<QH',(4<<60)|ino,len(name))+name,pack('<HH',6,len(links[p]))+links[p]))
  elif files[p]:
   data=files[p];blocks=(len(data)+B-1)//B
   alloc=m.allocate(image,loc['spaceman'],blocks)
   start=0
   for i in range(1,len(alloc)+1):
    if i<len(alloc) and alloc[i]==alloc[i-1]+1:continue
    first=alloc[start];n=i-start
    image.write(first,data[start*B:i*B].ljust(n*B,b'\0'))
    extents.append((pack('<Q',(2<<60)|first),pack('<QQI',(1<<60)|n,ino,1)))
    rows.append((pack('<QQ',(8<<60)|ino,start*B),pack('<QQQ',n*B,first,0)))
    start=i
   new_stream=pack('<QQQQQ',len(data),blocks*B,0,len(data),0)
   v=v[:92]+pack('<HH',2,m.u16(v,94)+40)+v[96:100]+pack('<BBH',8,32,40)+v[100:]+new_stream
   rows.extend([(pack('<Q',(6<<60)|ino),pack('<I',1))])
  rows.append((k,bytes(v)))
 rows.sort(key=lambda kv:m.catalog_sort_key(kv[0]))
 return rows,inos
m.catalog_records=recs
out.mkdir(parents=True,exist_ok=False)
with tempfile.TemporaryDirectory(dir=out) as td:
 tmp=Path(td); raw=tmp/'Data.apfs';dbr=tmp/'Data.dbr'
 with raw.open('xb') as f:f.truncate(meta['logical_bytes'])
 sp.run([tool/'mkapfs/mkapfs','-s','-L','Data','-U',meta['container_uuid'],'-u',meta['volume_uuid'],raw],check=True,stdout=sp.DEVNULL)
 image=m.Image(raw,True);loc=m.locate(image)
 extents=[]
 # Reserve body blocks before the original catalog writer opens its own image.
 rows,inos=recs(entries,meta['timestamp']*10**9)
 vsb=image.read(loc['vsb_bno']);er=m.u64(vsb,144);root=image.read(er)
 assert m.u32(root,36)==0 and m.fits(extents,True)
 extents.sort(key=lambda item:m.u64(item[0],0))
 info=bytearray(root[-m.INFO_SIZE:])
 struct.pack_into('<IIQQ',info,16,8,20,len(extents),1)
 node=m.variable_node(extents,root=True,leaf=True,level=0,info=info)
 node[:32]=root[:32]
 image.write(er,m.seal(node));image.close()
 m.catalog_records=lambda a,b:(rows,inos)
 stats=m.build_volume(raw,entries,meta['timestamp']*10**9)
 image=m.Image(raw,True);vsb=image.read(loc['vsb_bno'])
 used=sum((len(blob)+B-1)//B for blob in files.values())
 # Only fresh, single-volume seeds with no snapshots, clones or shared extents.
 # APFS counts metadata in fs_alloc_count, but not in the file allocation delta.
 trees=[loc['cat_bno'],er,loc['vol_omap_root_bno'],m.u64(vsb,152)]
 counts=[m.u64(image.read(bno),B-8) for bno in trees]
 assert counts==[stats['catalog_leaves']+1,1,1,1],counts
 metadata=1+sum(counts)
 assert m.u64(vsb,88)==metadata
 allocated,freed=struct.unpack_from('<QQ',vsb,224)
 assert allocated==freed
 physical=m.variable_records(image.read(er),B-m.INFO_SIZE)
 assert sum(m.u64(v,0)&m.OBJ_ID_MASK for k,v in physical)==used
 struct.pack_into('<Q',vsb,88,metadata+used)          # apfs_fs_alloc_count
 struct.pack_into('<Q',vsb,224,allocated+used)        # apfs_total_blocks_alloced
 assert m.u64(vsb,88)==metadata+m.u64(vsb,224)-m.u64(vsb,232)
 struct.pack_into('<QQQ',vsb,184,len(files),len(dirs),len(links))
 image.write(loc['vsb_bno'],m.seal(vsb));image.close()
 sp.run([tool/'apfsck/apfsck','-cuw',raw],check=True)
 print('apfsck passed',len(dirs),len(files),len(links),used,flush=True)
 # Independent file-content and owner/mode verification via 7-Zip.
 rows=sp.check_output(['7z','l','-slt',raw],text=True)
 got={}
 for row in rows.split('\n\n'):
  d=dict(line.split(' = ',1) for line in row.splitlines() if ' = ' in line)
  if 'Mode' in d and d.get('Alternate Stream','-')=='-':got[d['Path']]=d
 assert set(attrs)==set(got),(list(set(attrs)-set(got))[:5],list(set(got)-set(attrs))[:5])
 for p,(u,g,mode) in attrs.items():
  r=got[p];ft=stat.S_IFDIR if p in dirs else stat.S_IFREG if p in files else stat.S_IFLNK
  assert (int(r['User ID']),int(r['Group ID']),r['Mode'])==(u,g,stat.filemode(ft|mode)),p
  if p in links:assert r['Symbolic Link'].encode()+b'\0'==links[p]
 sp.run(['7z','x','-y','-o'+str(tmp/'readback'),raw,*files.keys()],stdout=sp.DEVNULL,check=True)
 for p,b in files.items():assert (tmp/'readback'/p).read_bytes()==b,p
 packer.pack(raw,dbr)
 m.compare_packed(packer,raw,dbr)
 rec=dict(metadata_blocks=metadata,file_blocks=used,fs_alloc_count=m.u64(vsb,88),total_blocks_alloced=m.u64(vsb,224),total_blocks_freed=m.u64(vsb,232),directories=len(dirs),files=len(files),links=len(links),logical_bytes=raw.stat().st_size,packed_bytes=dbr.stat().st_size,sha256=hashlib.sha256(dbr.read_bytes()).hexdigest())
 print(rec);dbr.replace(out/'data.dbr');(out/'data.json').write_text(json.dumps(rec,indent=2)+'\n')

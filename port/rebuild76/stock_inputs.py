from pathlib import Path
import subprocess as sp,tempfile,struct,fcntl,importlib.util,os,hashlib,sys
os.chdir(Path(__file__).resolve().parents[1])
root=Path("rebuild76").resolve()
if (root/"os-root").exists():raise SystemExit("Use an empty output directory")
p=Path('core/scripts/make-wallpaper-overlay.py').resolve()
s=importlib.util.spec_from_file_location('wall',p);w=importlib.util.module_from_spec(s);s.loader.exec_module(w)
anim,images=w.PROFILES[None]
with tempfile.TemporaryDirectory(dir=root) as td:
 img=Path(td)/'gpt.img'
 with Path(os.environ["T733_USERDATA_ROOT"]).open("rb") as f,img.open('xb') as dest:
  h=f.read(4096);assert h[:8]==b'SHNGROOT' and hashlib.sha256(h[:4064]).digest()==h[4064:]
  pos,total=struct.unpack_from('<QQ',h,56)
  assert (pos,total)==(1048576,6077580800)
  length=total//4096*4096
  fcntl.ioctl(dest,0x4020940D,struct.pack('qQQQ',f.fileno(),pos,length,0))
  f.seek(pos+length);dest.seek(length);dest.write(f.read(total-length))
 a=root/'os-root'
 sp.run(['7z','x','-y','-o'+str(a),str(img),anim+'/*','usr/libexec/debugserver','sbin/launchd','-ir!*.metallib'],check=True)
 assert hashlib.sha256((a/'sbin/launchd').read_bytes()).hexdigest()=='8cec9a3c44a443b08e977ccc5d577850316ad428c575dc01f09b018dbd5b6a25'
print('metallibs',len(list(a.rglob('*.metallib'))))
print('debugserver',(a/'usr/libexec/debugserver').stat().st_size)
print('wallpaper',[(f.name,f.stat().st_size) for f in (a/anim/'assets').glob('*')][:6])

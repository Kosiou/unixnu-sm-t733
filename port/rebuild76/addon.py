from pathlib import Path as P
import struct,zlib,os,uuid,subprocess,hashlib,sys
sys.path.insert(0,'diagnostics/v16')
from signcheck import check
assert __debug__
p=P('core/build/adreno-metal-plugin76').resolve()
b=p/'NativeAdrenoMetal.bundle'
o=P("rebuild76")
if any((o/name).is_symlink() or (o/name).exists() for name in ("system.addon","trust.bundle","base.addon")): raise SystemExit("Existing inputs must not be overwritten")
assert P('core/build/prime-list.txt').read_bytes() in (b/'NativeAdrenoMetal').read_bytes()
codes=sorted(bytes.fromhex(check(b/f)) for f in ('NativeAdrenoMetal','libvulkan_freedreno.dylib'))
d=P('device/.cache/inputs/trust.bundle').read_bytes()
import runpy
assert hashlib.sha256(d).hexdigest()==runpy.run_path("pairing.py")["pin"]("original_trust")
n,a,c=struct.unpack_from('<III',d)
assert n==2 and a==12
extra=struct.pack('<I16sI',2,uuid.uuid4().bytes,2)+b''.join(h+bytes([2,0,0,0]) for h in codes)
tc=struct.pack('<IIII',3,16,c+4,len(d)+4)+d[a:]+extra
(o/'trust.bundle').write_bytes(tc)
addon=o/'base.addon'
addon.unlink(missing_ok=True)
subprocess.run([sys.executable,'core/scripts/make-gpu-addon.py','--publish','--no-daemon','--wallpaper',o/'wallpaper',addon],check=True,env=dict(os.environ,ADRENO_PLUGIN_DIR=str(p)))
buf=bytearray(addon.read_bytes())
hdr=struct.unpack_from('<8sIIQ',buf)
assert hdr[0]==b'NGPUADD2' and len(buf)==hdr[3]
files={'preferences/backboardd-brightness.plist':P('device/package/backboardd-brightness.plist').read_bytes(),'addons/NativeAdrenoMetal.shadercapture':b'1\n','addons/NativeAdrenoMetal.display-policy':b'21H461-srgb-bgra8-1\n','addons/NativeAdrenoMetal.clients':b'backboardd\niconservicesagent\nKaleidoscopePoster\nAegirPoster\n'}
for name,data in files.items():
 s=name.encode()+bytes(1)
 t=zlib.compress(data,9)
 buf.extend(struct.pack('<IIQQ',len(s),0o644,len(data),len(t))+s+bytes(-len(s)%8)+t+bytes(-len(t)%8))
struct.pack_into('<IIQ',buf,8,hdr[1]+len(files),0,len(buf))
files['addons/NativeAdrenoMetal.publish']=b'1\n'
for path,pre in [(p/'NativeAdrenoMetal.bundle','addons/NativeAdrenoMetal.bundle/'),(o/'wallpaper','wallpaper/')]:
 for f in path.rglob('*'):
  if f.is_file():files[pre+f.relative_to(path).as_posix()]=f.read_bytes()
i=24
for _ in range(struct.unpack_from('<I',buf,8)[0]):
 n,m,size,k=struct.unpack_from('<IIQQ',buf,i);i+=24
 name=buf[i:i+n-1].decode();i+=(n+7)&~7
 data=zlib.decompress(buf[i:i+k]);i+=(k+7)&~7
 assert data==files.pop(name) and len(data)==size
assert not files and i==len(buf)
(o/'system.addon').write_bytes(buf)
print('PASS system addon',i)

"""Repackage the T733 12-2 release with our previously built USB-authenticated daemon."""
from pathlib import Path
import hashlib,gzip,subprocess as sp,sys,shlex,tempfile,os,re
if not __debug__: sys.exit("Assertions required")
here=Path(__file__).resolve().parents[3]/'artifacts/twrp-t733-usb-12-2'
import runpy
pin=runpy.run_path(str(here.parents[1]/'pairing.py'))['pin']
tree=Path(os.environ['T733_RECOVERY_SOURCE']).resolve(strict=True)
sys.path.insert(0,str(tree/'tools'))
from verify import unpack,verify
release=Path(sys.argv[1]).resolve()
testkey=Path(sys.argv[2]).resolve()
cloud=here.parent/'twrp-t733-usb-50828350747/recovery.img'
sha=lambda b:hashlib.sha256(b).hexdigest()
def rc(image):
    b=image.read_bytes()
    size=lambda i:int.from_bytes(b[i:i+4],'little')
    assert b[:8]==b'ANDROID!' and size(40)==2 and size(36)==4096
    offset=4096+((size(8)+4095)&~4095)
    return gzip.decompress(b[offset:offset+size(16)])
def repack(b,edits):
    out=bytearray()
    p=0
    while True:
        start=p
        assert b[p:p+6]==b'070701'
        fields=[int(b[i:i+8],16) for i in range(p+6,p+110,8)]
        p+=110
        name=b[p:p+fields[11]-1].decode().removeprefix('./')
        p=(p+fields[11]+3)&~3
        h=bytearray(b[start:p])
        data=b[p:p+fields[6]]
        p=(p+fields[6]+3)&~3
        if name in edits:
            data=edits[name]
            h[54:62]=f'{len(data):08x}'.encode()
        out.extend(h)
        out.extend(data)
        out.extend(b'\0'*(-len(out)%4))
        if name=='TRAILER!!!':break
    assert not b[p:].strip(b'\0')
    out.extend(b'\0'*(-len(out)%512))
    return bytes(out)
assert sha(release.read_bytes())==pin('twrp_release')
assert sha(cloud.read_bytes())==pin('twrp_build')
for image in (release,cloud):
    assert image.name=='recovery.img'
    sp.run(['avbtool','verify_image','--image',image,'--key',testkey],check=True)
original=rc(release)
files=unpack(original)
built=unpack(rc(cloud))
ad='system/bin/adbd'
index='ramdisk-files.sha256sum'
assert files['system/etc/init/hw/init.rc']==built['system/etc/init/hw/init.rc']
assert files['init.recovery.usb.rc']==built['init.recovery.usb.rc']
assert b'3.7.1_12-2' in files['system/bin/recovery']
assert not any('adb_keys' in n for n in files)
assert sha(files[ad])==pin('twrp_adbd')
def blob(name):
    return sp.check_output(['git','-C',tree,'show','17dd8593bf70610e2aeaa469f9680d546a2f9d35:'+name])
for name in files:
    if name.endswith('.ko'):
        assert files[name]==blob('recovery/root/'+name)
with tempfile.TemporaryDirectory() as t:
    tmp=Path(t)
    dev=tmp/'prebuilt'
    dev.mkdir()
    for name in ['Image','dtb','dtbo.img']:
        (dev/name).write_bytes(blob('prebuilt/'+name))
    daemon=tmp/'adbd'
    daemon.write_bytes(built[ad])
    libs=re.findall(r'Shared library: \[([^\]]+)\]',sp.check_output(['readelf','-d',daemon],text=True))
    assert len(libs)>=10
    for name in libs:
        f='system/lib64/'+name
        assert built[f]==files[f],f
    print(len(libs),'direct dependencies matched')
    def row(adb):return (sha(adb)+'  ./system/bin/adbd\n').encode()
    assert files[index].count(row(files[ad]))==1
    edits={ad:built[ad],index:files[index].replace(row(files[ad]),row(built[ad]))}
    ram=repack(original,edits)
    assert unpack(ram)==files|edits
    args=shlex.split(sp.check_output(['unpack_bootimg','--boot_img',release,'--out',tmp,'--format','mkbootimg'],text=True))
    assert (tmp/'kernel').read_bytes()==(dev/'Image').read_bytes()
    assert (tmp/'dtb').read_bytes()==(dev/'dtb').read_bytes()
    assert (tmp/'recovery_dtbo').read_bytes()==(dev/'dtbo.img').read_bytes()
    dst=tmp/'recovery.img'
    def pack():
        sp.run(['mkbootimg',*args,'--output',dst],check=True)
        with dst.open('ab') as fp:fp.write(b'SEANDROIDENFORCE')
    pack()
    assert dst.read_bytes()==release.read_bytes()[:97050640], 'release recreation'
    (tmp/'ramdisk').write_bytes(gzip.compress(ram,compresslevel=9,mtime=0))
    pack()
    sp.run(['avbtool','add_hash_footer','--image',dst,'--partition_size','101584896','--partition_name','recovery','--algorithm','SHA256_RSA4096','--key',testkey,'--salt',sha(dst.read_bytes())],check=True)
    sp.run(['avbtool','verify_image','--image',dst,'--key',testkey],check=True)
    assert unpack(rc(dst))==files|edits
    verify(dst.read_bytes(),tmp)
    target=here/'recovery.img'
    if target.exists():assert target.read_bytes()==dst.read_bytes()
    else:target.write_bytes(dst.read_bytes())
    print('PASS 12-2 release roundtrip, all ramdisk contents except authenticated adbd and checksum list unchanged')

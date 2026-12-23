"""Offline SM-T733 layout test. Never opens devices or writes partition images to hardware."""
from pathlib import Path
import os,sys,subprocess,struct,gzip,hashlib,tempfile
os.umask(0o077)
root=Path(__file__).resolve().parent
base=root/'device/build'
src=root/'inputs/T733XXS9DYF1'
fw=base/'uefi' if (base/'uefi/SHA256SUMS').is_file() else root/'inputs/76b/uefi'
tools=root/'uefi/.cache/mkbootimg'
def check(ok,msg):
    if not ok: raise ValueError(msg)
    print('OK',msg)
def run(*cmd,**kwargs):
    return subprocess.run(cmd,check=True,**kwargs)
for path in (src,fw):
    run('sha256sum','-c','SHA256SUMS',cwd=path)
boot=src/'boot.img'
payload=(fw/'BootShim-FD.gz').read_bytes()
check(gzip.decompress(payload)==(fw/'BootShim.bin').read_bytes()+(fw/'SILICIUM_UEFI.fd').read_bytes(),'BootShim and FD')
def align(n): return (n+4095)&~4095
with tempfile.TemporaryDirectory(dir=base) as tmp:
    t=Path(tmp)
    # Temporary v2 carrier solely for upstream kernel extraction. No device recovery input.
    carrier=t/'transport.bin'
    header=bytearray(4096)
    header[:8]=b'ANDROID!'
    struct.pack_into('<I',header,8,len(payload))
    struct.pack_into('<II',header,36,4096,2)
    carrier.write_bytes(header+payload)
    run(sys.executable,root/'uefi/Resources/Scripts/package_gts7fewifi_boot.py',
        '--recovery-image',carrier,'--stock-boot',boot,'--output-dir',t/'test',stdout=subprocess.PIPE)
    img=t/'test/boot.img'
    run(sys.executable,tools/'unpack_bootimg.py','--boot_img',img,'--out',t/'unpacked',stdout=subprocess.PIPE)
    with boot.open('rb') as f:
        hdr=f.read(4096)
        k,r=struct.unpack_from('<II',hdr,8)
        f.seek(4096+align(k))
        ram=f.read(r)
    check((t/'unpacked/kernel').read_bytes()==payload,'extracted kernel')
    check(len(ram)==r and (t/'unpacked/ramdisk').read_bytes()==ram,'unchanged device ramdisk')
    check(img.stat().st_size==boot.stat().st_size==96*1024**2,'96 MiB')
    with img.open('rb') as f:
        check(f.read(4096)==hdr[:8]+struct.pack('<I',len(payload))+hdr[12:],'v3 header except kernel size')
        check(f.read(align(len(payload)))==payload.ljust(align(len(payload)),b'\0'),'kernel padding')
        check(f.read(align(r))==ram.ljust(align(r),b'\0'),'ramdisk padding')
        check(f.read(16)==b'SEANDROIDENFORCE' and all(not chunk.strip(b'\0') for chunk in iter(lambda:f.read(1048576),b'')),'Samsung trailer and zero tail, no AVB footer')
    out=base/'boot-lab'
    out.mkdir(exist_ok=True)
    dest=out/'OFFLINE-ONLY-T733-boot.bin'
    with img.open('rb') as f: digest=hashlib.file_digest(f,'sha256').hexdigest()
    if dest.exists():
        with dest.open('rb') as f: check(hashlib.file_digest(f,'sha256').hexdigest()==digest,'same previous candidate')
    else: img.rename(dest)
    (out/'SHA256SUMS').write_text(f'{digest}  {dest.name}\n')
    print(digest)

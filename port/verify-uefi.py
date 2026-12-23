from pathlib import Path
from struct import unpack_from
import gzip, hashlib, subprocess, tomllib
root = Path(__file__).resolve().parent
src = root / 'uefi'
cfg = tomllib.loads((src/'Resources/Configs/gts7fewifi.toml').read_text())
out = root / 'device/build/uefi'
fv = src / 'Build/gts7fewifiPkg/DEBUG_CLANGPDB/FV'
fd = (fv/'SILICIUM_UEFI.fd').read_bytes()
shim = (src/'BootShim/BootShim.bin').read_bytes()
def check(ok, what):
    if not ok:
        raise ValueError(what)
    print('OK', what)
params = cfg['uefi_fd']['base'], cfg['uefi_fd']['size']
check(params == (0x9fc41000, 0x2bf000) and len(fd)==params[1], 'FD size and address configuration')
check(len(shim)==128 and shim[56:60]==b'ARM\x64' and all(unpack_from('<QQ',shim,i)==params for i in (8,112)), 'ARM64 BootShim header and constants')
check(fd[40:44]==b'_FVH' and unpack_from('<Q',fd,32)[0]==len(fd), 'FV signature and length')
n = unpack_from('<H',fd,48)[0]
check(n==72 and sum(unpack_from('<36H',fd))%65536==0, 'FV header checksum')
check(unpack_from('<IIII',fd,56)==(0x2bf,4096,0,0),'FV block map')
check(cfg['boot_image_kernel']==dict(kernel_compression='gzip',append_dtb=False),'kernel packing')
gz = gzip.compress(shim+fd,compresslevel=9,mtime=0)
check(gzip.decompress(gz)==shim+fd,'gzip round trip')
out.mkdir(parents=True,exist_ok=True)
files={'SILICIUM_UEFI.fd':fd,'BootShim.bin':shim,'BootShim-FD.gz':gz}
for name, data in files.items():
    (out/name).write_bytes(data)
(out/'SHA256SUMS').write_text(''.join(f'{hashlib.sha256(data).hexdigest()}  {name}\n' for name,data in files.items()))
subprocess.run(['sha256sum','-c','SHA256SUMS'],cwd=out,check=True)

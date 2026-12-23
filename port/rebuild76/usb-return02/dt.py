"""Check every stock device-tree overlay and its named restart field."""
from pathlib import Path
import struct, subprocess, tempfile
if not __debug__: raise SystemExit('assertions required')
b=Path('inputs/T733XXS9DYF1/dtbo.img').read_bytes()
magic,size,header,stride,count,base=struct.unpack_from('>6I',b)
assert magic==0xd7b7ab1e and size<=len(b) and header==stride==base==32 and count==3
def get(node,k,t='x'):
    return subprocess.check_output(['fdtget','-t',t,str(f),node,k],text=True).strip()
with tempfile.TemporaryDirectory() as tmp:
    f=Path(tmp)/'board.dtbo'
    for i in range(count):
        n,p=struct.unpack_from('>2I',b,base+i*stride)
        assert p+n<=size
        f.write_bytes(b[p:p+n])
        pmic,sdam,reason,client=[get('/__symbols__',name,'s') for name in
            ('pmk8350','pmk8350_sdam_2','restart_reason','reboot_reason')]
        assert get(pmic,'reg').split()[0]=='0' and pmic.endswith('/qcom,pmk8350@0')
        assert sdam==pmic+'/sdam@7100' and get(sdam,'reg')=='7100'
        assert get(sdam,'compatible','s')=='qcom,spmi-sdam'
        assert reason==sdam+'/restart@48' and get(reason,'reg')=='48 1' and get(reason,'bits')=='1 7'
        assert get(client,'compatible','s')=='qcom,reboot-reason'
        assert get(client,'nvmem-cell-names','s').split()[0]=='restart_reason'
        assert get(client,'nvmem-cells').split()[0]==get(reason,'phandle')
print('PASS all three stock PMK8350 restart_reason mappings')

# Generate board descriptions anew for each clean build.
target = Path('work/pen-refs')
target.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory() as tmp:
    for i in range(count):
        n, p = struct.unpack_from('>2I', b, base+i*stride)
        overlay = Path(tmp)/'board.dtbo'
        overlay.write_bytes(b[p:p+n])
        output = target/f'board{i}.dtb'
        if output.is_symlink():
            raise ValueError('Unexpected symlink for generated board')
        subprocess.run(['fdtoverlay','-i','uefi/.cache/device-vendor_boot/dtb',
                        '-o', output, overlay], check=True)

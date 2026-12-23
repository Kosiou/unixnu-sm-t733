"""Compile only the portable Scion QMI and kernel services for wpss. No hardware access."""
import json, os, runpy, subprocess as sp, sys, tarfile
from pathlib import Path
from radio_versions import TAG, bridge_name
if not __debug__: raise SystemExit('Assertions required')
if len(sys.argv) > 2: raise SystemExit('usage: build-bridge.py [stack-board-NN]')
BRIDGE = bridge_name(sys.argv[1] if len(sys.argv) == 2 else TAG)
os.umask(0o077)
here=Path(__file__).resolve().parent
cfg=runpy.run_path(str(here/'build-ath11k.py'))
root=cfg['root']
cache=root/'work/wifi-refs'
out=root/'device/build'/BRIDGE
out.mkdir(exist_ok=True)
files=cfg['files'].copy()
files['headers/bsd/sys/hakios.qrtr.h']=('https://raw.githubusercontent.com/Scion-Project/xnu/'+cfg['xnu']+'/bsd/sys/hakios.qrtr.h',
 'd9658ba4ddbc941cf201edfadbfdb38248c4939641d394eb7fecb50be1180e66')
for name,(url,digest) in files.items():
    if not name.startswith('headers/') and name!='scion.tar.gz':continue
    f=cache/name
    f.parent.mkdir(parents=True,exist_ok=True)
    if not f.exists():sp.run(['curl','-fsSL','--max-time','90',url,'-o',f],check=True)
    cfg['checked'](f,digest)
with tarfile.open(cache/'scion.tar.gz') as tar:
    def source(name):
        return tar.extractfile('scion-kernel-'+cfg['scion']+'/drivers/'+name).read().decode()
    qmi=source('modem/hakios.qmi.c')
    lx=source('wifi/lx/hakios.lx.c')
# Extract the generic functions verbatim from the pinned archive. No redwood
# memory map, interrupt numbers, board files, station configuration or MMIO.
def part(first,last):
    start=lx.index(first)
    return lx[start:lx.index(last,start)]
headers=part('#include <kern/clock.h>','#include <sys/hakios.input.h>')
headers+='#include <sys/hakios.lx.h>\n#include <sys/systm.h>\n'
headers+='extern kern_return_t thread_terminate(thread_t);\n'
portable=headers+part('static LCK_GRP_DECLARE(lx_lock_group','/* The radio')
portable+=part('void\nlx_os_panic','unsigned\nlx_os_option')
# Keep free-form diagnostics out of the panic record too.
assert portable.count('panic("%s", text);')==1
portable=portable.replace('panic("%s", text);','(void)text; panic("T733 ath11k fatal error");')
tree=Path(os.environ['T733_RESOLVED_TREE'])
recipes=tree/'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837'
record=json.loads((recipes/'bsd/DEVELOPMENT/bsd_init.o.json').read_text().strip().rstrip(','))
compile_source=runpy.run_path(str(root/'device/scripts/build-battery.py'))['compile_source']
objs=[]
sources=[('qmi',qmi),('lx_core',portable)]
for name in ('Apple','Return','Controller','Registers','Irq','Net','Ifnet','Diagnostics','Station','Profile','Transport'):
    sources.append((name.lower(),(here/f'Ath{name}.c').read_text()))
for stem,code in sources:
    src=out/(stem+'.c')
    src.write_text(code)
    obj=out/(stem+'.o')
    compile_source(record,src,obj,[here,cache/'headers/bsd',tree/'.cache/xnu-work/osfmk'],out)
    objs.append(obj)
cpp=json.loads((recipes/'iokit/DEVELOPMENT/IOPlatformExpert.cpo.json').read_text().strip().rstrip(','))
dma=out/'AthDma.o'
compile_source(cpp,here/'AthDma.cpp',dma,[here,tree/'.cache/xnu-work/osfmk'],out)
objs.append(dma)
registry=out/'AthRegistry.o'
compile_source(cpp,here/'AthRegistry.cpp',registry,[here,tree/'.cache/xnu-work/osfmk'],out)
objs.append(registry)
wire=out/'AthWire.o'
compile_source(cpp,here/'AthWire.cpp',wire,[here,cache/'headers/bsd',tree/'.cache/xnu-work/osfmk'],out)
objs.append(wire)
sp.run(['sha256sum','--check','SHA256SUMS'],cwd=here/'ath11k-host',check=True)
nm=cfg['symbols']
driver=here/'ath11k-host/ath11k.o'
cfg['checked'](here/'ath11k-t733.patch',(driver.parent/'source.patch.sha256').read_text().strip())
missing=set((driver.parent/'missing-wpss.txt').read_text().splitlines())
provided=set().union(*(nm(o,'-gU') for o in objs))
assert len(missing)==44 and missing<=nm(driver,'-u') and missing<=provided
assert not provided & nm(driver,'-gU')
archive=out/'libT733WifiCore.a'
temporary=out/'libT733WifiCore.new.a'
temporary.unlink(missing_ok=True)
sp.run(['llvm-ar','rcs',temporary,*objs],check=True)
assert sp.check_output(['llvm-ar','t',temporary],text=True).splitlines()==[o.name for o in objs]
linked=out/'check-linked.o'
ld=Path(os.environ['UNIXNU_TOOLCHAIN'])/'CommandLineTools/usr/bin/ld'
sp.run([ld,'-r','-arch','arm64',driver,'-force_load',temporary,'-o',linked],check=True)
imports=nm(linked,'-u')
assert not imports & missing
(out/'kernel-imports.txt').write_text(''.join(s+'\n' for s in sorted(imports)))
assert {'_lx_start','_lx_stop','_lx_prepare','_lx_transmit','_t733_scan_passive'}<=nm(linked,'-gU')
temporary.replace(archive)
(out/'remaining.txt').write_text(''.join(s+'\n' for s in sorted(missing-provided)))
assert not missing-provided
print('Resolved',len(missing & provided),'of',len(missing),'driver imports offline. Remaining',len(missing-provided))

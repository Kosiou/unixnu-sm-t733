"""Compile only the inactive table builder. No MMIO, publish or transport code."""
from pathlib import Path
import json,subprocess as sp
here=Path(__file__).resolve().parent
root=here.parents[1]
def dry_source():
    body=(here/'AthDma.cpp').read_text().split('uint64_t t733_dma_arm(void){')
    assert len(body)==2
    return body[0]+'''
extern "C" unsigned t733_dma_dry(void){
    if(load()!=Empty || root || tables.memory || data.memory)return 24;
    if(!t733_dma_prepare())return 25;
    bool prepared=load()==Built && root && data.prepared && tables.prepared;
    t733_dma_discard_inactive();
    return prepared && load()==Empty && !root && !data.memory && !tables.memory ? 0:26;
}
'''
def compile_dry(out):
    bridge=root/'device/build/ath11k-bridge'
    cmd=json.loads((bridge/'AthDma.command.json').read_text())
    src=out/'DmaDry.cpp'
    obj=out/'DmaDry.o'
    archive=out/'libT733DmaDry.a'
    assert not any(x.exists() or x.is_symlink() for x in (src,obj,archive))
    assert cmd[:5]==[str(root/'toolchain/llvm/bin/clang-24'),'-xc++',str(here/'AthDma.cpp'),'-o',str(bridge/'AthDma.o')]
    src.write_text(dry_source())
    cmd[2]=str(src)
    cmd[4]=str(obj)
    record,=(root/'device/build/rebuild76').glob('*/*/gts7fewifi/tree/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json')
    cwd=json.loads(record.read_text().strip().rstrip(','))['directory']
    sp.run(cmd,cwd=cwd,check=True)
    names=sp.check_output(['llvm-nm','-g',obj],text=True)
    assert '_t733_dma_dry' in names and not any(k in names for k in ('_t733_dma_arm','_t733_dma_publish','_lx_os_'))
    sp.run(['llvm-ar','rcs',archive,obj],check=True)
    return archive

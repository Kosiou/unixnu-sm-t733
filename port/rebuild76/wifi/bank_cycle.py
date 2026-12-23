"""Re-use the private WPSS26 allocator, with no path to firmware or DMA publication."""
from pathlib import Path
import json,subprocess as sp
here=Path(__file__).resolve().parent
root=here.parents[1]
def source():
    split=(here/'AthDma.cpp').read_text().split('bool t733_dma_publish(')
    assert len(split)==2
    return split[0]+(here/'BankCycle.inc').read_text()
def compile_cycle(out):
    bridge=root/'device/build/ath11k-bridge'
    cmd=json.loads((bridge/'AthDma.command.json').read_text())
    src=out/'BankCycle.cpp'
    obj=out/'BankCycle.o'
    archive=out/'libBankCycle.a'
    assert not any(x.exists() or x.is_symlink() for x in (src,obj,archive))
    assert cmd[:5]==[str(root/'toolchain/llvm/bin/clang-24'),'-xc++',str(here/'AthDma.cpp'),'-o',str(bridge/'AthDma.o')]
    src.write_text(source())
    cmd[2]=str(src)
    cmd[4]=str(obj)
    record,=(root/'device/build/rebuild76').glob('*/*/gts7fewifi/tree/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json')
    cwd=json.loads(record.read_text().strip().rstrip(','))['directory']
    sp.run(cmd,cwd=cwd,check=True)
    names=sp.check_output(['llvm-nm','-g',obj],text=True)
    assert '_t733_bank_cycle' in names and '_t733_dma_arm' in names and not any(k in names for k in ('_t733_dma_publish','_lx_os_'))
    sp.run(['llvm-ar','rcs',archive,obj],check=True)
    return archive

"""Compare complete archived DPU route scans without booting a survey kernel."""
from pathlib import Path
import ctypes as ct,re,subprocess as sp,tempfile
from board import root,report,cells,symbol
if not __debug__:raise SystemExit('assertions required')
here=Path(__file__).resolve().parent
m=report()
smmu=symbol('apps_smmu')
assert cells(smmu,'reg')[:2]==[0x15000000,0x100000]
assert int(m['stream_id'],16)==0x1c00 and int(m['stream_mask'],16)==1
actlr=cells(smmu,'qcom,actlr')
assert len(actlr)%3==0
assert all((actlr[i]^sid)&~actlr[i+1] for i in range(0,len(actlr),3) for sid in (0x1c00,0x1c01))
header=rb'base=15000000 bytes=100000\r?\nT733 DPU: SMMU scr0=(\w{8}) id0=(\w{8}) id1=(\w{8}) id2=(\w{8}) gfsr=(\w{8}) '
row=rb'T733 DPU: SMMU-route(\d+) smr=([0-9a-f]{8}) s2cr=([0-9a-f]{8}) valid=(\d) sid=([0-9a-f]{4}) mask=([0-9a-f]{4}) display=([0-9a-f]+) type=(\d) cb=(\d+)\r?\n'
with tempfile.TemporaryDirectory() as d:
    lib=Path(d)/'replay.so'
    sp.run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-I',here,'-shared','-O2','-fPIC',
            '-x','c++','-','-o',lib],input=b'''
#include "AthRoute.h"
using R=t733::ath::Routes;
extern "C" bool verify(const unsigned *data,unsigned stage,unsigned change){
    unsigned count=0;
    return R::check([&](unsigned off){return data[off/4]^(++count==change?1u:0u);},R::Stage(stage));
}
''',check=True)
    check=ct.CDLL(str(lib)).verify
    check.argtypes=[ct.POINTER(ct.c_uint),ct.c_uint,ct.c_uint]
    check.restype=ct.c_bool
    complete=0
    for f in sorted((root/'logs/t733-console').glob('*.raw')):
        for part in f.read_bytes().split(b'T733 DPU: SMMU capture begin ')[1:]:
            hdr=re.match(header,part)
            rows=re.findall(row,part)
            if not hdr or [int(r[0]) for r in rows]!=list(range(77)):continue
            regs=(ct.c_uint*1024)()
            for i,x in zip([0,8,9,10,18],hdr.groups()):regs[i]=int(x,16)
            for i,(_,smr,route,*fields) in enumerate(rows):
                s,r=int(smr,16),int(route,16)
                flags,sid,mask,display,kind,bank=fields
                assert (s>>31,s&32767,(s>>16)&32767,(r>>16)&3,r&255)==(
                    int(flags),int(sid,16),int(mask,16),int(kind),int(bank))
                regs[512+i]=s
                regs[768+i]=r
            assert check(regs,0,0) and not check(regs,1,0)
            complete+=1
    if not complete:raise SystemExit('no complete archive')
    print('PASS',complete,'complete archived pre-USB route snapshots, no WLAN mapping')
    # The two later stages below are synthetic. Never treat them as live evidence.
    regs[768+6]=9
    assert check(regs,1,0) and not check(regs,3,0)
    regs[768+9]=10
    assert check(regs,2,0) and not check(regs,3,0)
    regs[512+9]=0x80011c00
    assert check(regs,3,0) and not check(regs,1,0)
    for pos in range(1,319):assert not check(regs,3,pos)
    for i in (0,1,3,4,8,9,11,60):
        regs[768+9]=i
        assert not check(regs,3,0)
    print('PASS synthetic USB handoff, route conflicts and 318 single-read faults')

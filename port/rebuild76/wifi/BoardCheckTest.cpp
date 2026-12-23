// Host-only. Same code as the TLMM reader and USB observer.
#include <initializer_list>
#include <cassert>
#include <cstdint>
#include <cstdio>
static uint32_t regs[0x100000/4],cfg[2],level[2],reads;
static bool online=true, panicking,ready_usb=true,return_pending,change;
struct Pin {bool handler;};
static Pin pins[176];
using IOInterruptState=int;
static int lock=0;
static bool ready(unsigned n){assert(n==18 || n==19);return online;}
static int IOSimpleLockLockDisableInterrupt(int &v){assert(!v);return ++v;}
static void IOSimpleLockUnlockEnableInterrupt(int &v,int x){assert(v==1 && x==1);--v;}
static unsigned read(unsigned pin,unsigned off){
    assert(lock && (pin==18 || pin==19) && (!off || off==4));
    if(off){if(change)cfg[pin-18]^=1;return level[pin-18];}
    return cfg[pin-18];
}
#include "CableInputs.inc"
static struct { unsigned smmu,smmu_size,stream,protected_stream,protected_bank; } board={0x15000000,0x100000,0xe0,0x80,3};
static struct { unsigned smmu;bool dtr,configured,failed,reconnect; } u={1,true,true,false,false};
static uint32_t read_reg(unsigned base,unsigned off){
    assert(base==1 && !(off&3));
    assert(off==0 || off==0x20 || off==0x24 || off==0x28 || off==0x48 ||
          (off>=0x800 && off<=0x930) || (off>=0xc00 && off<=0xd30) ||
           off==0x8a000 || off==0x8a7f4 || off==0x8a058 ||
          (off>=0x8a020 && off<=0x8a02c));
    reads++;
    return regs[off/4];
}
#define ready ready_usb
#include "UsbWlanCheck.h"
#undef ready
static int first(){
    bool pending=true;
    t733_observations o{};
    int rc=t733_board_check(&pending,&o,1);
    assert(!lock && (pending==(rc<0)));
    return rc;
}
int main(){
    regs[0]=0x290406;regs[8]=0x4c017e4d;regs[9]=0x6000003d;regs[10]=0x5111;
    const unsigned input[]={0x800000c0,0x80000100,0x80000060,0x80000080,0x84020900,
                            0x800000a0,0x800000e0,0x801104e4,0x801104e4};
    const unsigned banks[]={0,1,2,3,4,5,9,6,7};
    for(unsigned i=0;i<77;++i){
        regs[512+i]=i<9?input[i]:0;
        regs[768+i]=i<9?banks[i]:0x200ff;
    }
    for(unsigned i=0;i<77;++i){
        regs[768+i]^=1;assert(first()==int(100+i));regs[768+i]^=1;
    }
    for(unsigned i=0;i<7;++i){
        unsigned off=i==0?0:i==1?0x7f4:i==2?0x58:0x20+(i-3)*4;
        auto &v=regs[(0x8a000+off)/4];v=2u-(i<2);
        assert(first()==(i<3?int(i+4):7));v=0;
    }
    online=false;assert(first()==9);online=true;
    for(unsigned i=0;i<2;++i){
        pins[18+i].handler=true;assert(first()==9);pins[18+i].handler=false;
        for(unsigned b:{2u,3u,4u,5u,9u}){cfg[i]=1u<<b;assert(first()==9);}
        cfg[i]=0;
    }
    change=true;assert(first()==9);change=false;
    for(int n=0;n<4;++n){
        bool pending=true;
        t733_observations o{};
        level[0]=n&1;level[1]=n>>1;
        assert(t733_board_check(&pending,&o,100)==-1);
        unsigned before=reads;
        assert(t733_board_check(&pending,&o,100000099)==-1 && reads==before);
        assert(t733_board_check(&pending,&o,100000100)==-1 && o.samples==2);
        assert(t733_board_check(&pending,&o,200000100)==0 && o.samples==3 && !pending && o.cable==n);
        before=reads;
        assert(t733_board_check(&pending,&o,300000100)==-1 && reads==before);
    }
    bool pending=true;
    t733_observations o{};
    assert(t733_board_check(&pending,&o,1)==-1);
    level[1]=0;
    assert(t733_board_check(&pending,&o,100000001)==10 && !pending);
    puts("PASS board observer: 77 route conflicts, busy bank, roots, pin mode, changed input, sampling and one-shot");
}

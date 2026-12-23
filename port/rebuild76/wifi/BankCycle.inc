#include "WlanReservation.h"
#include "WlanCold.h"
namespace {
struct BankBus {
    const t733_wlan_window &w;
    unsigned last=0;
    bool owned()const{return w.owned && w.owned() && w.mapping && !(reinterpret_cast<uintptr_t>(w.mapping)&4095);}
    template<class T> T fetch(unsigned off)const{
        auto x=*reinterpret_cast<volatile T *>(w.mapping+off);
        __asm__ volatile("dsb sy":::"memory");
        return x;
    }
    uint32_t read(unsigned off)const{return fetch<uint32_t>(off);}
    uint64_t read64(unsigned off)const{return fetch<uint64_t>(off);}
    template<class T> void store(unsigned off,T x){
        ++last;
        __asm__ volatile("dsb sy":::"memory");
        *reinterpret_cast<volatile T *>(w.mapping+off)=x;
        __asm__ volatile("dsb sy":::"memory");
    }
    void write(unsigned off,uint32_t x){store(off,x);}
    void write64(unsigned off,uint64_t x){store(off,x);}
    void delayUs(){IODelay(1);}
};
}
extern "C" unsigned t733_bank_cycle(unsigned *detail){
    using namespace t733::ath;
    t733_wlan_window w{};
    if(!t733_wlan_take_window(&w))return 1;
    BankBus bus{w};
    ColdBank bank{};
    WlanContext ctx{};
    if(!bus.owned() || !t733_dma_prepare())return 2;
    if(!bank.prepare(bus)){
        t733_dma_discard_inactive();
        *detail=bank.diff;
        return 10+bank.step;
    }
    if(!ctx.available(bus)){t733_dma_discard_inactive();return 21;}
    // Keep the allocation pinned even on an ambiguous write or timeout.
    // No PAS, radio memory publication, firmware or scan in this test.
    const uint64_t table=t733_dma_arm();
    if(!table)return 22;
    const bool attached=ctx.attach(bus,table)==table;
    *detail=bus.last;
    bool ok=attached && ctx.active(bus) && ctx.healthy(bus);
    if(ok){
        IOSleep(20);
        ok=ctx.healthy(bus) && ctx.active(bus);
    }
    if(!ctx.detach(bus,table,true)){*detail=bus.last;return 23;}
    if(!bank.retired(bus))return 24;
    if(!ok)return attached?25:26;
    *detail=0;
    return 0;
}

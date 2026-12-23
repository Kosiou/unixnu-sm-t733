// Host only. Exercise the actual transformed allocators on synthetic registers.
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <thread>
#include <vector>
#include "SmmuTakeover.h"
alignas(4096) static uint32_t regs[0x100000/4];
static struct {unsigned smmu,smmu_size,stream,protected_bank;} board={0x15000000,0x100000,0xe0,3};
static struct {uintptr_t smmu;unsigned long long pa;} u={(uintptr_t)regs,0};
enum { DMA_SIZE=4096 };
static unsigned writes;
static uint32_t read_reg(uintptr_t base,unsigned off){
    assert(base==u.smmu && off<sizeof(regs) && !(off&3));
    return regs[off/4];
}
static void write_reg(uintptr_t base,unsigned off,uint32_t v){
    assert(base==u.smmu && off<sizeof(regs) && !(off&3));
    assert(off!=0x824 && off!=0xc24 && off!=0x1828 && off!=0x1028 && off!=0x8a000);
    ++writes;
    regs[off/4]=v;
}
#include "UsbAllocator.inc"
static void reset(){
    for(auto &r:regs)r=0;
    regs[8]=0x4c017e4d;regs[9]=0x6000003d;regs[10]=0x5111;
    for(unsigned i=0;i<9;i++){
        regs[512+i]=0x80000200+i;
        regs[768+i]=i;
        regs[1024+i]=0x10000;
    }
    regs[512+3]=0x80000080;
    regs[512+6]=0x800000e0;
    writes=0;
    wlan_stream_ready=false;
}
int main(){
    auto read=[](unsigned off){return read_reg(u.smmu,off);};
    auto write=[](unsigned off,uint32_t v){write_reg(u.smmu,off,v);};
    auto plan=[&]{return planUfsSmmu(0x80,0x80000000,4096,read);};
    reset();
    auto p=plan();
    assert(!p.error && p.reuse && p.bank==3 && p.slot==3);
    assert(!configureUfsSmmu(p,0x80,read,write));
    assert(configure_stream() && wlan_stream_ready && regs[768+6]==9);
    reset();
    p.slot=9;assert(configureUfsSmmu(p,0x80,read,write) && !writes);
    p.slot=3;p.bank=10;assert(configureUfsSmmu(p,0x80,read,write) && !writes);
    regs[768+3]=10;assert(plan().error);
    reset();regs[512+9]=regs[512+3];regs[512+3]=0;
    regs[768+9]=3;assert(plan().error);
    reset();regs[512+9]=regs[512+6];regs[512+6]=0;
    assert(!configure_stream() && !writes);
    reset();regs[(128+9)*1024]=1;
    assert(configure_stream() && regs[768+6]==11 && !wlan_stream_ready);
    reset();regs[8]=0x4c017e0a;regs[9]=0x6000000b;
    regs[512+3]=0x80000303;regs[512+6]=0x80000306;
    assert(plan().error && !configure_stream() && !writes);
    reset();regs[9]=0x6000000b;regs[512+3]=0x80000303;
    p=plan();assert(!p.error && p.bank==9 && p.slot!=9);
    auto *mapped=(volatile uint8_t*)regs;
    t733_wlan_window lease{};
    assert(!t733_wlan_take_window(&lease) && !wlan_owned());
    assert(!wlan_publish(mapped+1,board.smmu,sizeof(regs),6,9,0xe0,3));
    assert(!wlan_publish(mapped,board.smmu,sizeof(regs),9,9,0xe0,3));
    assert(!wlan_publish(mapped,board.smmu,sizeof(regs),6,10,0xe0,3));
    assert(!wlan_publish(mapped,board.smmu,sizeof(regs),6,9,0xe0,4));
    assert(!t733_wlan_take_window(&lease));
    std::atomic<unsigned> wins{},claims{};
    std::vector<std::thread> threads;
    for(unsigned i=0;i<16;++i)threads.emplace_back([&]{
        if(wlan_publish(mapped,board.smmu,sizeof(regs),6,9,0xe0,3))++wins;
        t733_wlan_window window{};
        if(t733_wlan_take_window(&window)){
            assert(window.mapping==mapped && window.owned());
            ++claims;
        }
    });
    for(auto &t:threads)t.join();
    assert(wins==1 && claims==1 && wlan_owned() && !t733_wlan_take_window(&lease));
    puts("PASS reserved USB/UFS slots, banks, writes, rejected layouts and concurrent one-shot grant");
}

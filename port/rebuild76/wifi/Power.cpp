// SM7325 DRV2 active TCS and the established QMP channel. Single worker after GPU ready.
#include "Power.h"
namespace t733 {
namespace {
void fence() {
#if defined(__aarch64__)
    __asm__ volatile("dsb sy" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}
using Window=volatile uint32_t *;
uint32_t get(Window m,unsigned off) { uint32_t v=m[off/4]; fence(); return v; }
void set(Window m,unsigned off,uint32_t value) { m[off/4]=value; fence(); }
unsigned base(unsigned slot) { return 0xd00+672*slot; }
constexpr uint32_t mx=0x30010,cx=0x30000,xo=0x300b0;
}
bool Power::inspect(const Resources &r) {
    if (r.mx.addr!=mx || r.cx.addr!=cx || r.xo.addr!=xo ||
        r.mx.level!=8 || r.cx.level!=6 || r.xo.level!=3) return false;
    uint32_t cfg=get(rsc,12);
    if (((cfg>>12)&63)<2 || (cfg>>27)<8) return false;
    unsigned count=0;
    for (unsigned i=0;i<2;i++) {
        unsigned b=base(i);
        if (get(rsc,b+0x1c)) return false;
        if (get(rsc,b+0x34)!=mx || get(rsc,b+0x34+20)!=cx || get(rsc,b+0x34+140)!=xo) continue;
        before={get(rsc,b+0x38),get(rsc,b+0x38+20),get(rsc,b+0x38+140)};
        if (before.mx>15 || before.cx>15 || before.xo!=3) return false;
        slot=1-i;
        ++count;
    }
    if (count!=1) return false;
    boost={before.mx>8?before.mx:8,before.cx>6?before.cx:6,3};
    return true;
}
bool Power::qmp(bool on) {
    if (get(aop,0)!=0x4d41494c || get(aop,4)!=1 || get(aop,20)!=0xffff ||
        get(aop,40)!=0xffff || get(aop,48)!=0xffff) return false;
    unsigned bytes=get(aop,52),off=get(aop,56);
    if (off<64 || off%4 || off>1024 || bytes<100 || bytes>1024-off || get(aop,off)) return false;
    static const char enable[96]="{class: image, res: load_state, name: wpss, val: on}";
    static const char disable[96]="{class: image, res: load_state, name: wpss, val: off}";
    const char *msg=on?enable:disable;
    for (unsigned pos=0;pos<96;pos+=4) {
        uint32_t word=0;
        for(unsigned j=0;j<4;++j) word|=uint32_t(msg[pos+j])<<(8*j);
        set(aop,off+4+pos,word);
    }
    set(aop,off,96); set(send,0,0);
    for(unsigned n=0;n<500;n++) { if (!get(aop,off)) return true; delay(1); }
    return false;
}
#if !defined(WPSS_VERSION) || WPSS_VERSION < 8
bool Power::apply(Vote v) {
    if (slot>1 || v.mx>15 || v.cx>15 || v.xo!=3) return false;
    const unsigned b=base(slot), bit=1u<<slot;
    if (get(rsc,b+0x1c)) return false;
    auto poll=[&](unsigned off,uint32_t mask,uint32_t val) {
        for(unsigned i=0;i<100;i++) {
            if ((get(rsc,off)&mask)==val) return true;
            delay(1);
        }
        return false;
    };
    uint32_t control=get(rsc,b+0x14);
    uint32_t steps[]={control&~0x1000000u,control&~0x1010000u,0x10000};
    for(auto step:steps) {
        set(rsc,b+0x14,step);
        if (!poll(b+0x14,~0u,step)) return false;
    }
    set(rsc,0xd08,bit);
    if (!poll(0xd04,bit,0)) return false;
    const uint32_t addr[]={mx,cx,xo},values[]={v.mx,v.cx,v.xo};
    for(unsigned n=0;n<3;n++) {
        set(rsc,b+0x30+20*n,0x10108);
        set(rsc,b+0x34+20*n,addr[n]);
        set(rsc,b+0x38+20*n,values[n]);
    }
    set(rsc,b+0x10,7); set(rsc,b+0x1c,7); set(rsc,b+0x14,0x1010000);
    if (!poll(0xd04,bit,bit)) return false;
    bool ok=true;
    for(unsigned n=0;n<3;n++) if (!poll(b+0x3c+20*n,0x10100,0x10100)) ok=false;
    set(rsc,b+0x1c,0); set(rsc,0xd08,bit);
    return ok;
}
#endif
}

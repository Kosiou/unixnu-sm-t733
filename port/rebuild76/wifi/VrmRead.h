// Single-command reads on DRV2 TCS1. Never program CMD_MSGID_WRITE.
// A returned value by itself is not proof of vote ownership or measured voltage.
#pragma once
#include "EqualVote.h"
#include "WlanResources.h"
namespace t733 {
namespace vrm {
constexpr uint32_t readRequest=8u|(1u<<8);
static_assert(!(readRequest&(1u<<16)),"read only");
#if WPSS_VERSION == 16
// Compare reads of the three recorded TCS0 requests before and after VRM.
// TCS1 has 16 entries on the targeted DRV. Never reuse a completed slot.
constexpr unsigned slots=15;
constexpr uint32_t targets[slots]={
    equal::address[0],equal::address[1],equal::address[2],
    0x40000,0x40004,0x40008,0x40100,0x40104,0x40108,0x40200,0x40204,0x40208,
    equal::address[0],equal::address[1],equal::address[2]};
constexpr unsigned base=3;
inline unsigned referenceMask(const uint32_t *values) {
    unsigned mask=0;
    for(unsigned i=0;i<3;++i){
        if(values[i]==equal::value[i])mask|=1u<<i;
        if(values[i+12]==equal::value[i])mask|=8u<<i;
    }
    return mask;
}
#else
constexpr unsigned base=0;
constexpr unsigned slots=9;
constexpr uint32_t targets[slots]={0x40000,0x40004,0x40008,0x40100,0x40104,0x40108,0x40200,0x40204,0x40208};
#endif
static_assert(slots<=16,"TCS1 capacity");
struct Result {
    unsigned sent=0,done=0,cleaned=0,polls=0,irqSeen=0,last=0;
    uint32_t replies[slots]{},states[slots]{};
    const char *reason="database";
};
inline bool match(const WlanResources &w){
    return w.groups==4 && w.vrmCount==66 && w.found==7 && !w.bad && w.repeated==7 &&
           w.smps==0x186 && w.xo==targets[base] && w.cx==targets[base+3] && w.rf==targets[base+6];
}
template<class IO> bool idle(IO &io){
    using namespace equal;
    return peer(io) && io.read(status)==1 && !io.read(irq) &&
           !io.read(enable) && !io.read(wait) && !io.read(ctrl);
}
template<class IO> bool empty(IO &io,unsigned first){
    using namespace equal;
    if(!idle(io))return false;
    for(unsigned i=first;i<slots;++i)
        for(unsigned j=0;j<5;++j)if(io.read(field(i,j)))return false;
    return true;
}
template<class IO> void readAll(IO &io,const WlanResources &w,Result &r){
    using namespace equal;
    if(!match(w) || r.sent || r.done || r.cleaned)return;
    for(unsigned i=0;i<slots;++i){
        r.reason="baseline";
        if(!empty(io,i))return;
        const unsigned msg=field(i,0),addr=field(i,1),data=field(i,2),state=field(i,3),reply=field(i,4);
        const uint32_t bit=1u<<i,a=targets[i];
        auto cleanup=[&](bool submitted){
            const unsigned c=io.read(ctrl),e=io.read(enable),b=io.read(wait);
            const uint32_t m=io.read(msg),t=io.read(addr);
            if(io.read(status)!=1 || io.read(data) || (e && e!=bit) || (b && b!=bit) ||
               (m && m!=readRequest) || (t && t!=a))return false;
            if(submitted){
                if(c!=trigger || e!=bit || b!=bit || t!=a || m!=readRequest ||
                   (io.read(state)&0x10100)!=0x10100)return false;
                if(!put(io,ctrl,mode))return false;
            }else if(c && c!=mode)return false;
            if(c && !put(io,ctrl,0))return false;
            if(e && !put(io,enable,0))return false;
            if(b && !put(io,wait,0))return false;
            if(submitted && (io.read(irq)&2))io.write(ack,2);
            if(m && !put(io,msg,0))return false;
            if(t && !put(io,addr,0))return false;
            return idle(io) && !io.read(msg) && !io.read(addr) && !io.read(data);
        };
        r.reason="program";
        if(!put(io,ctrl,mode) || !put(io,msg,readRequest) || !put(io,addr,a) ||
           !put(io,wait,bit) || !put(io,enable,bit) || !peer(io) || io.read(status)!=1 ||
           io.read(irq) || io.read(ctrl)!=mode || io.read(enable)!=bit || io.read(wait)!=bit ||
           io.read(msg)!=readRequest || io.read(addr)!=a || io.read(data) || io.read(state) || io.read(reply)){
            if(!cleanup(false))r.reason="cleanup";
            return;
        }
        ++r.sent;
        io.write(ctrl,trigger);
        r.reason="timeout";
        unsigned k=0;
        for(;k<=500;++k){
            ++r.polls;
            r.irqSeen|=io.read(irq);
            r.last=io.read(state);
            if((r.last&0x10100)==0x10100 && io.read(status)==1)break;
            if(k<500)io.pause();
        }
        if(k>500)return;
        r.states[i]=r.last;
        r.replies[i]=io.read(reply);
        ++r.done;
        const bool stable=io.read(reply)==r.replies[i] && io.read(state)==r.last;
        r.reason="cleanup";
        if(!cleanup(true))return;
        ++r.cleaned;
        r.reason="invalid";
        if(!stable || k>=100 || (r.irqSeen&~2u) || r.last!=0x10101 ||
           ((i>=base && i<base+9) && r.replies[i]>(i%3==0?8191u:i%3==1?1u:7u)))return;
    }
    r.reason="ok";
}
}
}

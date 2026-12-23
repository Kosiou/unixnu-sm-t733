#include "EqualVote.h"
#include <cassert>
#include <cstring>
using namespace t733::equal;
namespace {
struct Mock {
    uint32_t regs[0x10000/4]={};
    bool readyFlag=true, stayBusy=false, failPeer=false, changed=false;
    unsigned writes=0, starts=0, clears=0, ticks=0, delay=2, drop=0, signal=0, fault=0;
    uint32_t &reg(unsigned o) { assert(o%4==0 && o<sizeof(regs)); return regs[o/4]; }
    Mock() {
        reg(12)=0x800c8104; reg(gpu)=1;
        reg(gpu+0x10)=255; reg(gpu+0x14)=trigger; reg(gpu+0x18)=reg(status)=1;
        for (unsigned i=0;i<8;++i) reg(gpu+0x3c+20*i)=0x10101;
        for (unsigned i=0;i<3;++i) {
            const auto a=gpu+0x34+20*gpuIndex[i];
            reg(a)=address[i]; reg(a+4)=value[i];
        }
    }
    bool ready() {return readyFlag && !(failPeer && writes);}
    uint32_t read(unsigned off) {return reg(off);}
    void write(unsigned off,uint32_t v) {
        bool allowed=off==ctrl || off==wait || off==enable || (off==ack && v==2 && (reg(irq)&2));
        for (unsigned i=0;i<3;++i)
            for (unsigned j=0;j<3;++j) allowed|=off==field(i,j);
        assert(allowed);
        assert(!starts || (reg(status)==1 && !fault && ticks>=delay));
        ++writes;
        if (drop==writes) return;
        if (off==ack) {++clears; reg(irq)&=~v; return;}
        if (off==ctrl && v==trigger) {
            assert(reg(ctrl)==mode && reg(wait)==7 && reg(enable)==7 && !starts);
            for (unsigned i=0;i<3;++i) {
                assert(reg(field(i,0))==0x10108);
                assert(reg(field(i,1))==address[i] && reg(field(i,2))==value[i]);
            }
            ++starts; reg(status)=0;
        }
        if (off==ctrl && !v) assert(reg(ctrl)!=trigger);
        reg(off)=v;
    }
    void pause() {
        if (!starts || ++ticks!=delay) return;
        reg(status)=!stayBusy;
        reg(irq)=signal;
        for (unsigned i=0;i<3;++i) reg(field(i,3))=0x10101;
        reg(field(2,3))&=~fault;
        if (changed) reg(enable)=8;
    }
};
void refuse(Mock io) {
    const auto r=test(io);
    assert(!io.writes && !r.submitted && !r.complete && !r.cleaned && !strcmp(r.reason,"baseline"));
}
}
int main() {
    for (unsigned off : (unsigned[]){12,gpu,gpu+0x10,gpu+0x14,gpu+0x18,gpu+0x1c,irq,enable,status,wait,ctrl}) {
        Mock m; m.reg(off)^=1; refuse(m);
    }
    {Mock m; m.readyFlag=false; refuse(m);}
    for (unsigned i=0;i<3;++i) {
        for (unsigned j=0;j<4;++j) {Mock m; m.reg(field(i,j))=0x10101; refuse(m);}
        for (unsigned j=0;j<2;++j) {Mock m; m.reg(gpu+0x34+20*gpuIndex[i]+4*j)++; refuse(m);}
    }
    for (unsigned i=0;i<8;++i) {Mock m; m.reg(gpu+0x3c+20*i)=0; refuse(m);}
    for (unsigned d=1;d<=501;++d) for (unsigned irqBits=0;irqBits<=3;++irqBits) {
        Mock m; m.delay=d; m.signal=irqBits;
        const auto r=test(m);
        assert(r.intact && r.submitted && m.starts==1);
        if (d==501) {
            assert(!r.complete && !r.cleaned && r.enable==7 && r.ctrl==trigger && r.polls==501);
            continue;
        }
        assert(r.complete && r.late==(d>=100) && r.cleaned && r.irqSeen==irqBits);
        assert(!r.enable && !r.wait && !r.ctrl && r.mask==1 && r.status==1);
        assert(r.irq==(irqBits&1) && m.clears==(irqBits>>1));
        for (unsigned i=0;i<3;++i) for (unsigned j=0;j<3;++j) assert(!m.reg(field(i,j)));
    }
    for (unsigned n=1;n<=12;++n) {
        Mock m; m.drop=n; auto r=test(m);
        assert(!r.submitted && !m.starts && r.cleaned && r.intact);
    }
    {Mock m; m.failPeer=true; auto r=test(m); assert(!r.submitted && r.cleaned && !r.intact);}
    for (unsigned n=0;n<3;++n) {
        Mock m; m.signal=2; m.stayBusy=n==0; m.fault=n==1?256:n==2?65536:0;
        auto r=test(m); assert(!r.complete && !r.cleaned && !m.clears && r.irqSeen==2 && r.enable==7);
    }
    {Mock m; m.changed=true; auto r=test(m); assert(r.complete && !r.cleaned && r.enable==8);}
    for (unsigned n=13;n<=27;++n) {
        Mock m; m.signal=2; m.drop=n; auto r=test(m);
        assert(r.submitted && !r.cleaned && r.intact);
    }
}

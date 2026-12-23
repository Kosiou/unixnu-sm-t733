#include "VrmRead.h"
#include <initializer_list>
#include <cassert>
using namespace t733;
using namespace t733::equal;
namespace {
constexpr unsigned count=vrm::slots;
unsigned expectedAddr(unsigned i){
#if WPSS_VERSION == 16
    if(i<3 || i>=12)return i%3==0?0x30010:i%3==1?0x30000:0x300b0;
    i-=3;
#endif
    return 0x40000+0x100*(i/3)+4*(i%3);
}
unsigned response(unsigned i){
#if WPSS_VERSION == 16
    if(i<3 || i>=12)return i%3==2?3:2;
#endif
    return i%3==0?900:i%3==1?1:4;
}
struct Mock {
    unsigned buf[0x10000/4]{};
    unsigned sent=0,writes=0,skip=0,delay=2,ticks=0,signal=0,failAt=0,modeFail=0;
    bool active=false;
    unsigned &reg(unsigned o){assert(!(o%4) && o<sizeof(buf));return buf[o/4];}
    Mock(){
        reg(12)=0x800c8104;reg(gpu)=1;
        reg(gpu+16)=255;reg(gpu+20)=trigger;reg(gpu+24)=reg(status)=1;
        for(unsigned i=0;i<8;++i)reg(gpu+0x3c+20*i)=0x10101;
        for(unsigned i=0;i<3;++i){
            reg(gpu+0x34+20*gpuIndex[i])=address[i];
            reg(gpu+0x38+20*gpuIndex[i])=value[i];
        }
    }
    bool ready(){return !(sent && sent==failAt && modeFail==6);}
    unsigned read(unsigned o){return reg(o);}
    void write(unsigned o,unsigned v){
        assert(!active);
        bool allowed=o==ctrl || o==enable || o==wait || (o==ack && v==2 && (reg(irq)&2));
        for(unsigned i=0;i<count;++i){
            allowed|=o==field(i,0) && (!v || v==0x108);
            allowed|=o==field(i,1) && (!v || v==vrm::targets[i]);
        }
        assert(allowed);
        if(++writes==skip)return;
        if(o==ack){reg(irq)&=~v;return;}
        if(o==ctrl && v==trigger){
            assert(reg(ctrl)==mode && sent<count && reg(status)==1 && reg(enable)==(1u<<sent) && reg(wait)==reg(enable));
            assert(reg(field(sent,0))==0x108 && !reg(field(sent,2)) && !reg(field(sent,3)));
            assert(reg(field(sent,1))==expectedAddr(sent));
            ++sent;ticks=0;active=true;reg(status)=0;
        }
        reg(o)=v;
    }
    void pause(){
        if(!active || ++ticks!=delay)return;
        const unsigned i=sent-1;
        unsigned fault=sent==failAt?modeFail:0;
        if(fault==1)return;
        reg(irq)=signal;
        reg(field(i,3))=fault==2?0x101:fault==3?0x10102:0x10101;
        reg(field(i,4))=fault==4?~0u:response(i);
        if(fault==5)reg(enable)=1u<<15; // Reserved slot outside both probe ranges.
        if(fault==7)reg(field(i,1))=0x40400;
        active=false;reg(status)=1;
    }
    vrm::Result run(bool valid=true){
        WlanResources w{};w.xo=0x40000;w.cx=0x40100;w.rf=0x40200;w.found=7;
        w.groups=4;w.vrmCount=66;w.smps=0x186;w.repeated=valid?7:0;
        vrm::Result r{};vrm::readAll(*this,w,r);return r;
    }
};
}
int main(){
    unsigned maxWrites=0;
    for(unsigned irqBit:{0u,2u}){
        for(unsigned d=1;d<=101;++d){
            Mock m;m.delay=d;m.signal=irqBit;auto r=m.run();
            assert(!m.active && m.sent==(d<100?count:1u) && r.cleaned==m.sent && r.done==m.sent && r.irqSeen==irqBit);
            assert(vrm::idle(m));
            if(d<100){
                maxWrites=m.writes;
#if WPSS_VERSION == 16
                assert(vrm::referenceMask(r.replies)==63);
#endif
                for(unsigned i=0;i<count;++i){
                    assert(r.replies[i]==response(i));
                    assert(!m.reg(field(i,0)) && !m.reg(field(i,1)));
                }
            }
        }
    }
    for(unsigned skip=1;skip<=maxWrites;++skip){
        Mock m;m.skip=skip;m.signal=2;
        auto r=m.run();assert(r.cleaned<count && r.sent<=count);
    }
    for(unsigned i=1;i<=count;++i){
        for(unsigned f=1;f<=7;++f){
            Mock m;m.failAt=i;m.modeFail=f;auto r=m.run();
#if WPSS_VERSION == 16
            if(f==4 && (i<=3 || i>12)){
                assert(r.sent==15 && r.cleaned==15);
                assert(vrm::referenceMask(r.replies)==(63u^(1u<<(i<=3?i-1:i-10))));
                continue;
            }
#endif
            assert(r.sent==i && (r.cleaned<i || f==3 || f==4));
            assert(r.reason[0]!='o');
        }
        for(unsigned j=0;j<5;++j){
            Mock m;m.reg(field(i-1,j))=1;auto r=m.run();
            assert(!r.sent && !m.writes);
        }
    }
    {Mock m;assert(!m.run(false).sent && !m.writes);}
    {Mock m;m.reg(irq)=2;assert(!m.run().sent && !m.writes);}
    {Mock m;m.reg(gpu+0x34)=0;assert(!m.run().sent && !m.writes);}
}

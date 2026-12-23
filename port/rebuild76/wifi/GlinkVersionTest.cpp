#include "GlinkVersion.h"
#include <cassert>
#include <cstring>
#include <vector>
using namespace t733;
using glink::Action;
namespace {
constexpr unsigned d=0x10100,t=0x11000,r=0x16000;
struct Fake {
    std::vector<uint32_t> mem=std::vector<uint32_t>(kSmemBytes/4);
    WpssState base{},s{};
    glink::Probe p{};
    unsigned notices=0,writes=0,skip=0,reads=0,alter=0;
    uint32_t &at(unsigned pos) {assert(!(pos&3));return mem.at(pos/4);}
    uint32_t read(unsigned pos) {
        assert((pos>=d && pos<d+16) || (pos>=t && pos<t+16) || (pos>=r && pos<r+16384));
        return at(pos) ^ (++reads==alter ? 8:0);
    }
    void write(unsigned pos,unsigned value) {
        assert(pos==d+4 || pos==d+8 || (pos>=t && pos<t+16));
        if (++writes!=skip) at(pos)=value;
    }
    void notify(){
        assert(!notices && at(d+4)==16 && at(d+8)==8);
        assert(at(t)==0x10000 && at(t+8)==0x10001 && at(t+4)==at(t+12));
        ++notices;
    }
    Fake(unsigned features=1) {
        base.partition={0x10000,0x20000};base.descriptor={d,32};
        base.tx={t,16384};base.outbound={0x10400,340};
        s=base;s.rx={r,16384};s.inbound={0x10800,340};s.peer={0,0,3,6,0};
        at(d+12)=8;at(r)=0x10000;at(r+4)=features;
        for(unsigned i=0;i<16;i+=4)at(t+i)=0xaaaaaaaa;
    }
    Action poll(){
        s.queuedTx=(at(d+4)-at(d))&glink::mask;
        s.queuedRx=(at(d+12)-at(d+8))&glink::mask;
        return p.poll(*this,base,s);
    }
    void send(){
        assert(poll()==Action::Wait && p.sent && !p.ack && !p.negotiated());
        assert(notices==1 && writes==6 && at(t+4)==(at(r+4)&1));
    }
    void push(unsigned value) {
        at(r+at(d+12))=value;
        at(d+12)=(at(d+12)+4)&glink::mask;
    }
    void ack(){push(0x10001);push(p.selected);}
    void open(unsigned cid=7){push(cid<<16|2);push(7);push(0x52435049);push(0xaa005254);}
};
}
int main(){
    for(unsigned f: {0u,1u,2u,3u,~0u})for(unsigned order=0;order<2;++order){
        Fake b(f);b.send();
        for(unsigned i=0;i<4;++i) assert(b.poll()==Action::Wait && b.notices==1);
        if(order)b.open();
        b.ack();
        if(!order)b.open();
        assert(b.poll()==Action::Wait && !b.p.negotiated());
        b.at(d)=16;
        assert(b.poll()==Action::Stop && b.p.negotiated() && b.p.ipcrtr && b.p.cid==7);
        assert(b.at(d+8)==(order?8:16) && b.notices==1 && b.writes==(order?6:7));
    }
    {Fake b;b.send();b.at(d)=16;b.ack();b.poll();b.poll();
     assert(b.p.negotiated() && !b.p.ipcrtr);b.open();b.at(r+24)^=1;b.poll();
     assert(!b.p.ipcrtr && b.p.opens==1 && b.at(d+8)==16);}
    for(unsigned i=0;i<13;++i) {
        Fake b;
        switch(i){
        case 0:b.s.rx.offset=t;break;
        case 1:b.s.descriptor.offset+=4;break;
        case 2:b.s.peer.kernel=1;break;
        case 3:b.at(r)=0x20000;break;
        case 4:b.at(r)=0x10001;break;
        case 5:b.at(d+12)=16;break;
        case 6:b.at(d+12)=1;break;
        case 7:b.at(d+8)=16376;b.at(d+12)=0;break;
        case 8:b.at(d+4)=8;break;
        case 9:b.s.rx.offset=0xfffffffc;break;
        case 10:b.at(d+12)=16384;break;
        case 11:b.s.tx.length=0;break;
        case 12:b.s.partition.length=0xffffffff;break;
        }
        assert(b.poll()==Action::Stop && !b.notices && !b.writes && b.p.failed);
    }
    for(unsigned i=1;i<=6;++i){
        Fake b;b.skip=i;assert(b.poll()==Action::Stop && !b.notices && !b.p.sent);
    }
    for(unsigned i=1;i<=22;++i) {
        Fake b;b.alter=i;b.poll();assert(!b.notices && !b.p.sent);
    }
    for(unsigned i=0;i<8;++i) {
        Fake b;b.send();b.at(d)=16;b.ack();
        switch(i){
        case 0:b.at(r+12)=2;break;
        case 1:b.at(r+8)=0x20001;break;
        case 2:b.at(r+8)=9;break;
        case 3:b.at(d+4)=0;break;
        case 4:b.at(d+8)=0;break;
        case 5:b.s.rx.offset+=8;break;
        case 6:b.skip=7;break;
        case 7:b.at(r+8)=2;b.at(r+12)=~0u;break;
        }
        assert(b.poll()==Action::Stop && b.p.failed && !b.p.negotiated() && b.notices==1);
    }
    {Fake b;b.send();b.at(d)=16;b.ack();b.poll();
     b.p.tail=b.at(d+8)=b.at(d+12)=16376;
     b.open();assert(b.poll()==Action::Stop && b.p.ipcrtr && b.at(d+8)==16376);}
    {Fake b;b.send();b.at(d)=16;b.push(2);b.push(7);
     assert(b.poll()==Action::Wait && !b.p.ipcrtr && !b.p.ack && b.at(d+8)==8);}
    {Fake b;uint32_t ipcc=0;glink::Io io{reinterpret_cast<uint8_t*>(b.mem.data()),&ipcc};
     b.s.queuedRx=8;b.p.poll(io,b.base,b.s);assert(ipcc==(24u<<16) && b.p.sent);}
}

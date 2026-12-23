#pragma once
// Isolated fake SMEM. TX writes and RX consumption are checked separately.
#include "Ipcrtr.h"
#include <cassert>
#include <vector>
#include <initializer_list>
using namespace t733;
using namespace t733::glink;
namespace {
constexpr unsigned d=0x10100,t=0x11000,r=0x16000;
struct Fake {
    std::vector<unsigned> mem=std::vector<unsigned>(0x20000/4);
    WpssState base{},s{};
    Probe g{};
#ifdef T733_ATH_QUERIES
    QueryChannel c{};
#else
    Channel c{};
#endif
    unsigned notices=0,writes=0,skip=0,reads=0,alter=0;
    unsigned &at(unsigned i){ assert(!(i&3));return mem.at(i/4); }
    unsigned read(unsigned pos) {
        assert((pos>=d && pos<d+16) || (pos>=t && pos<t+16384) || (pos>=r && pos<r+16384));
        return at(pos) ^ (++reads==alter?8:0);
    }
    void write(unsigned pos,unsigned val) {
        assert(pos==d+4 || pos==d+8 || (pos>=t && pos<t+16384));
        if (++writes!=skip) at(pos)=val;
    }
    void notify(){++notices;}
    Fake(){
        base.partition={0x10000,0x10000};base.descriptor={d,32};base.tx={t,16384};base.outbound={0x10400,340};
        s=base;s.rx={r,16384};s.inbound={0x10800,340};s.peer={0,0,3,6,0};
        at(d+12)=8;at(r)=0x10000;at(r+4)=7;s.queuedRx=8;
        assert(g.poll(*this,base,s)==Action::Wait && g.sent);
        at(d)=16;push({0x10001,1,op(2,3),4,0x434241,0,op(2,2),7,0x52435049,0x5254,op(2,4),4,0x474645,0});
        states();assert(g.poll(*this,base,s)==Action::Wait && g.ack);
        states();assert(g.poll(*this,base,s)==Action::Stop && g.ipcrtr && g.cid==2);
        assert(g.opens==3 && g.negotiated() && notices==1);
        reads=writes=0;
    }
    void push(std::initializer_list<unsigned> words) {
        assert(!(words.size()&1));
        for(auto w:words) {at(r+at(d+12))=w;at(d+12)=(at(d+12)+4)&mask;}
    }
    void states(){s.queuedRx=(at(d+12)-at(d+8))&mask;s.queuedTx=(at(d+4)-at(d))&mask;}
    void drain(){at(d)=at(d+4);}
    Action poll(){states();return c.poll(*this,base,s,g);}
    void checkTx(std::initializer_list<unsigned> words){
        states();assert(s.queuedTx==4*words.size());unsigned p=at(d);
        for(auto w:words){assert(at(t+p)==w);p=(p+4)&mask;}
        drain();
    }
    void open(){
        poll();assert(!c.rx && c.skipped==1);
        poll();checkTx({op(4,2),0,op(2,1),7,0x52435049,0x5254});
        poll();assert(c.rx && !c.opened && c.skipped==2);
        push({op(4,1),0});poll();
#if WPSS_VERSION >= 12
        checkTx({op(5,1),5,2048,1,2048,2,2048,3,2048,4,2048,5});
#else
        checkTx({op(5,1),1,2048,1});
#endif
        assert(c.offered && c.opened);
    }
    void intent(){push({op(5,2),2,32,9,2048,33});poll();}
    void sent(){
        checkTx({op(9,1),33,52,0,1,2,1,ctrl,0,20,~0u,ctrl,2,0,0,0,0,0});
        assert(c.hello && !c.success());
    }
    void hello(unsigned id=1){
        push({op(9,2),id,52,0,1,2,13,ctrl,0,20,~0u,ctrl,2,0,0,0,0,0});
    }
    void got(){poll();checkTx({op(6,1),1});assert(c.received && c.peer.node==13);}
    void done(unsigned type=14){push({op(type,2),33});poll();}
};
}

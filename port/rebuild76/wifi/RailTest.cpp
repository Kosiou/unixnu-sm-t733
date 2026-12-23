#include "RailCycle.h"
#include <cassert>
#include <cstring>
using namespace t733;
using namespace t733::equal;
#include "RailMock.h"
int main(){
    for (unsigned i=0;i<9;++i) for(unsigned j=0;j<4;++j) {
        Mock m;m.reg(field(i,j))=0x10101;
        assert(!rails::run(m,db).success && !m.writes);
    }
    for(unsigned i=0;i<6;++i) {
        Resources a=db;
        uint32_t *items[]={&a.cx.addr,&a.cx.level,&a.mx.addr,&a.mx.level,&a.xo.addr,&a.xo.level};
        ++*items[i];Mock m;
        assert(!rails::run(m,a).success && !m.writes);
    }
    for(unsigned bits=0;bits<8;++bits) for(unsigned idle=0;idle<2;++idle)
        for(unsigned d=1;d<=99;++d) {
            Mock m;m.logIdle=idle;m.signals=bits;m.delay[1]=d;m.delay[2]=100-d;
            const auto c=rails::run(m,db);
            assert(c.success && c.safe && c.restored && !c.retry && !m.elevated && m.sent==3);
            assert(c.raise.polls==1+d && c.restore.polls==101-d);
            assert(m.ackCount==unsigned(__builtin_popcount(bits)));
            assert(!m.reg(enable) && !m.reg(ctrl) && !m.reg(wait) && m.reg(gpu)==1);
        }
    for(unsigned i=1;i<=3;++i) {
        for(unsigned modeId=0;modeId<3;++modeId) {
            Mock m;m.signals=7;
            if(modeId==0)m.delay[i-1]=501;
            if(modeId==1)m.held=i;
            if(modeId==2)m.incomplete=i;
            const auto c=rails::run(m,db);
            assert(!c.success && !c.safe && !c.restored && m.active && m.sent==i);
            assert(m.reg(enable)==(7u<<(9-3*i)));
        }
        for(unsigned delay=100;delay<=500;++delay) {
            Mock m;m.delay[i-1]=delay;
            const auto c=rails::run(m,db);
            assert(c.safe && !c.success && !m.elevated && m.sent==(i==1?1u:3u));
            assert(c.restored==(i!=1));
        }
        {Mock m;m.newOwner=i;const auto c=rails::run(m,db);assert(!c.safe && !c.success && m.sent==i);}
        {Mock m;m.corrupt=i;const auto c=rails::run(m,db);assert(!c.safe && !c.success && m.sent==i);}
    }
    for(unsigned i=1;i<=2;++i) {
        Mock m;m.stale=i;
        auto c=rails::run(m,db);
        assert(!c.success && !c.restored && m.sent==i && c.safe==(i==1));
    }
    Mock base;base.signals=7;
    assert(rails::run(base,db).success);
    for(unsigned n=1;n<=base.writes;++n) {
        Mock m;m.signals=7;m.skip=n;
        auto c=rails::run(m,db);
        assert(!c.success && !(c.safe && m.elevated));
        if(n>=base.startWrites[2]-12 && n<base.startWrites[2])
            assert(c.retry && c.restored && c.safe && m.sent==3);
        if(n==base.startWrites[2]) assert(!c.retry && !c.safe && !c.restored && m.sent==2);
    }
}

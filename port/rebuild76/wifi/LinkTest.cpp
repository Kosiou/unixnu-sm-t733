#include "Link.h"
#include <cassert>
#include <cstring>
#include <vector>
using namespace t733;
namespace {
void put(std::vector<uint8_t>& mem, unsigned at, unsigned v) {
    for(unsigned i=0;i<4;++i) mem.at(at+i)=v>>(i*8);
}
void testLink() {
    constexpr unsigned table=kSmemBytes-4096, row=table+32, p=0x10000, size=0x20000;
    std::vector<uint8_t> m(kSmemBytes);
    auto w=[&](unsigned pos,uint32_t v){put(m,pos,v);};
    w(92,12<<16); w(192,1);
    w(table,0x434f5424); w(table+4,1); w(table+8,1);
    w(row,p); w(row+4,size); w(row+12,13<<16); w(row+16,64);
    w(p,0x54525024); w(p+4,13<<16); w(p+8,size); w(p+16,size);
    unsigned low=32;
    for (auto id:{478,479}) {
        unsigned bytes=id==478?32:16384;
        w(p+low,0xa5a5u|(unsigned(id)<<16)); w(p+low+4,bytes);
        low+=16+bytes;
    }
    w(p+12,low);
    assert(low==16480); // WPSS02 observed first free offset
    memset(m.data()+p+low,0xaf,size-low);
    uint32_t mutex=0,send=0;
    LinkReport r{};
    using R=LinkResult;
    assert(publishWpss({nullptr,&mutex,&send},r)==R::InvalidMapping);
    assert(publishWpss({m.data()+1,&mutex,&send},r)==R::InvalidMapping);
    auto run=[&](){return publishWpss({m.data(),&mutex,&send},r);};
    auto refuses=[&](R expected) {
        auto before=m;
        auto owner=mutex;
        assert(run()==expected && !r.notified && !send && owner==mutex && before==m);
    };
    for (unsigned owner:{1u,2u,13u,0xffffffffu}) {
        mutex=owner; refuses(R::Busy);
    }
    mutex=0;
    w(table+8,2); w(row+48,p+64); w(row+52,4096); refuses(R::InvalidSmem);
    w(row+48,p-1); w(row+52,2); refuses(R::InvalidSmem);
    w(row+48,0xffffffff); refuses(R::InvalidSmem);
    w(table+8,1);
    w(p+48,8); w(p+52,8); refuses(R::Active);
    w(p+48,0); w(p+52,0);
    w(p+56,8); refuses(R::Active);
    w(p+56,0);
    w(p+12,0xffffffff); refuses(R::InvalidSmem);
    w(p+12,low);
    auto expected=m;
    OutboundPlan plan{};
    WpssState s{};
    assert(wpssInspect(m.data(),m.size(),s)==SmemResult::Ok);
    assert(planOutbound(s,low,size,plan)==PlanResult::Prepared);
    memcpy(expected.data()+p+low,plan.record,360);
    put(expected,p+12,low+360);
    assert(run()==R::Published);
    assert(!mutex && send==0x180002 && r.notified && r.observed==340);
    assert(m==expected);
    send=0;
    refuses(R::Active);
}
void testDb() {
    std::vector<uint8_t> m(0x20000);
    Resources r{};
    using R=DbResult;
    auto test=[&](R result) {
        auto before=m;
        assert(arcResources(m.data(),m.size(),r)==result && before==m);
        if (result!=R::Ok) assert(!r.cx.addr && !r.mx.addr && !r.xo.addr);
    };
    assert(arcResources(nullptr,m.size(),r)==R::Invalid);
    assert(arcResources(m.data(),8,r)==R::Invalid);
    test(R::Invalid);
    put(m,4,0x0c0330db);
    test(R::Missing);
    put(m,8,3); put(m,12,128|(3<<16));
    const char *names[]={"cx.lvl","mx.lvl","xo.lvl"};
    for(unsigned i=0;i<3;++i) {
        unsigned e=144+i*24;
        memcpy(m.data()+e,names[i],6);
        put(m,e+16,0x30000+4*i);
        put(m,e+20,8|(8*i<<16));
        put(m,272+8*i,128<<16);
        put(m,276+8*i,i==0?384:256|(448<<16));
    }
    test(R::Ok);
    assert(r.cx.level==2 && r.mx.level==3 && r.xo.level==3);
    put(m,276,256); test(R::Level);
    put(m,276,384);
    put(m,164,7); test(R::Entry);
    put(m,164,8);
    put(m,184,0x30000); test(R::Entry);
    put(m,184,0x30004);
    put(m,12,0xffff0080); test(R::Table);
    put(m,12,0x3ffff); put(m,164,0xffff0008); test(R::Entry);
}
}
// Synthetic levels reproducing only the observed selectors, not a board dump.
static void testObservedSelectors() {
    std::vector<uint8_t> db(0x20000);
    put(db,4,0x0c0330db); put(db,8,3); put(db,12,128|(3<<16));
    const char *ids[]={"cx.lvl","mx.lvl","xo.lvl"};
    const unsigned addresses[]={0x30000,0x30010,0x300b0};
    for(unsigned i=0;i<3;i++) {
        const unsigned e=144+i*24;
        memcpy(db.data()+e,ids[i],6);
        put(db,e+16,addresses[i]);
        if(i==2) continue;
        put(db,e+20,32|(i*32<<16));
        const unsigned selector=i?8:6;
        for(unsigned j=0;j<=selector;j++) {
            unsigned value=j==selector?384:32*j;
            db.at(272+32*i+2*j)=value&255;
            db.at(273+32*i+2*j)=value>>8;
        }
    }
    Resources r{};
    assert(arcResources(db.data(),db.size(),r)==DbResult::Ok);
    assert(r.cx.addr==addresses[0] && r.cx.level==6);
    assert(r.mx.addr==addresses[1] && r.mx.level==8);
    assert(r.xo.addr==addresses[2] && r.xo.level==3);
}
int main() { testLink(); testDb(); testObservedSelectors(); }

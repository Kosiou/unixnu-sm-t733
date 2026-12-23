// Build a synthetic 128 KiB partition matching the observed lengths, not
// physical offsets. No device or raw SMEM dump is required.
#include "Outbound.h"
#include <cassert>
#include <cstring>
#include <vector>
using namespace t733;
int main() {
    constexpr unsigned table=kSmemBytes-4096, row=table+32, p=0x10000, size=0x20000;
    std::vector<uint8_t> m(kSmemBytes);
    auto w=[&](unsigned pos,uint32_t v){ for(unsigned i=0;i<4;i++) m.at(pos+i)=v>>(8*i); };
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
    m.at(p+low-1)=0x75;
    w(p+12,low);
    WpssState s{};
    assert(wpssInspect(m.data(),m.size(),s)==SmemResult::Ok);
    const auto original=m;
    OutboundPlan plan{};
    using R=PlanResult;
    auto check=[&](WpssState state, unsigned l,unsigned h,R result){
        assert(planOutbound(state,l,h,plan)==result);
        if(result!=R::Prepared) {
            assert(!plan.first && !plan.next);
            for (auto v:plan.record) assert(v==0);
        }
    };
    check(s,low,low+360,R::Prepared);
    check(s,low,low+352,R::NoSpace);
    check(s,low+1,size,R::Unaligned);
    check(s,low-8,size,R::WrongLayout);
    check(s,low+8,low,R::WrongLayout);
    check(s,low,0xffffffff,R::WrongLayout);
    auto bad=s; bad.partition.offset=0xfffffff8; check(bad,low,size,R::WrongLayout);
    bad=s; bad.tx.offset=s.descriptor.offset; check(bad,low,size,R::WrongLayout);
    bad=s; bad.queuedTx=8; check(bad,low,size,R::Active);
    bad=s; bad.rx.length=16384; check(bad,low,size,R::Active);
    bad=s; bad.inbound.length=340; check(bad,low,size,R::Active);
    check(s,low,size,R::Prepared);
    assert(m==original && plan.first==low && plan.next==low+360);
    auto *item=plan.record+16;
    const uint8_t header[]={0x24,0x53,0x4d,0x50,1,1,0,0,0,0,13,0,16,0,2,0,0,0,0,0};
    assert(!memcmp(item,header,20));
    assert(!memcmp(item+20,"master-kernel",14) && !memcmp(item+40,"wlan",5));
    for(unsigned i=34;i<344;i++) if(i<40 || i>=45) assert(!item[i]);
    PeerState inbound{};
    assert(!t733WpssPeer(item,340,&inbound));
    memcpy(&m.at(p+low),plan.record,sizeof(plan.record));
    w(p+12,plan.next);
    assert(!memcmp(&m.at(p+32),&original.at(p+32),low-32));
    assert(wpssInspect(m.data(),m.size(),s)==SmemResult::Ok);
    assert(s.outbound.offset==p+low+16 && s.outbound.length==340 && !s.peer.ready());
    check(s,plan.next,size,R::Active);
}

#include "Outbound.h"
namespace t733 {
namespace {
void put16(uint8_t *p, uint16_t v) {
    p[0]=uint8_t(v);
    p[1]=uint8_t(v>>8);
}
void put32(uint8_t *p, uint32_t v) {
    put16(p,uint16_t(v));
    put16(p+2,uint16_t(v>>16));
}
bool outsideGap(SmemRange range, SmemRange part, uint32_t low, uint32_t high) {
    if (range.offset < part.offset || range.offset % 8) return false;
    uint32_t start=range.offset-part.offset;
    if (start<48 || start>part.length || range.length>part.length-start) return false;
    return start+range.length<=low || start>=high;
}
}
// Only the quiescent geometry observed on WPSS01 is supported. low/high must
// be from the same validated snapshot as s. Offsets are partition-relative.
PlanResult planOutbound(const WpssState &s, uint32_t low, uint32_t high, OutboundPlan &out) {
    out.first=out.next=0;
    for (auto &v: out.record) v=0;
    const auto p=s.partition;
    if (p.length!=131072 || p.offset<4096 || p.offset>kSmemBytes-4096-p.length ||
        low<32 || low>high || high>p.length || s.descriptor.length!=32 || s.tx.length!=16384)
        return PlanResult::WrongLayout;
    if (s.inbound.length || s.outbound.length || s.rx.length || s.queuedTx || s.queuedRx ||
        s.peer.present) return PlanResult::Active;
    if ((p.offset|low|high)%8) return PlanResult::Unaligned;
    if (!outsideGap(s.descriptor,p,low,high) || !outsideGap(s.tx,p,low,high) ||
        !(s.descriptor.offset+32<=s.tx.offset || s.tx.offset+16384<=s.descriptor.offset))
        return PlanResult::WrongLayout;
    if (high-low<sizeof(out.record)) return PlanResult::NoSpace;
    out.first=low;
    out.next=low+sizeof(out.record);
    auto *e=out.record;
    put16(e,0xa5a5);
    put16(e+2,616);
    put32(e+4,344);
    put16(e+8,4);
    auto *item=e+16;
    put32(item,0x504d5324);
    item[5]=1; // SSR_ACK support
    put16(item+10,13); // AP -> WPSS
    put16(item+12,16);
    constexpr char kernel[]="master-kernel", wlan[]="wlan";
    for (unsigned i=0;i<sizeof(kernel);++i) item[20+i]=kernel[i];
    for (unsigned i=0;i<sizeof(wlan);++i) item[40+i]=wlan[i];
    put16(item+14,2);
    item[4]=1; // Final wire image only, with no IPCC notification.
    return PlanResult::Prepared;
}
}

// T733 only. Single attempt per boot, no spin or sleep while holding the TCSR lock.
#include "Link.h"
namespace t733 {
namespace {
static unsigned busy;
static inline void barrier() {
#if defined(__aarch64__)
    __asm__ volatile("dsb sy" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}
static volatile uint32_t &reg(volatile uint8_t *p) {
    return *reinterpret_cast<volatile uint32_t *>(p);
}
static uint32_t load32(const uint8_t *p) {
    return p[0] | uint32_t(p[1])<<8 | uint32_t(p[2])<<16 | uint32_t(p[3])<<24;
}
// Before permitting any mutation, exclude aliases with other SMEM partitions.
bool exclusive(volatile uint8_t *m, SmemRange p) {
    auto *toc=m+kSmemBytes-4096;
    uint32_t n=reg(toc+8), matches=0;
    if (!n || n>(4096-32)/48) return false;
    for (uint32_t i=0;i<n;++i) {
        auto *row=toc+32+i*48;
        uint32_t a=reg(row),len=reg(row+4);
        if (!len) continue;
        if (a>kSmemBytes || len>kSmemBytes-a) return false;
        if (a==p.offset && len==p.length) {
            uint32_t h=reg(row+12);
            if (h!=13 && h!=(13u<<16)) return false;
            ++matches;
        } else if (a<p.offset+p.length && p.offset<a+len) return false;
    }
    return matches==1;
}
LinkResult locked(LinkIo io,LinkReport &r) {
    using R=LinkResult;
    WpssState s{};
    auto *m=io.smem;
    if (wpssInspect(m,kSmemBytes,s)!=SmemResult::Ok || !exclusive(m,s.partition))
        return R::InvalidSmem;
    auto *p=m+s.partition.offset;
    r.low=reg(p+12); r.high=reg(p+16);
    OutboundPlan plan{};
    auto result=planOutbound(s,r.low,r.high,plan);
    r.planned=unsigned(result);
    if (result!=PlanResult::Prepared) return result==PlanResult::Active?R::Active:R::Layout;
    auto *d=m+s.descriptor.offset;
    for (unsigned i=0;i<16;i+=4) if (reg(d+i)) return R::Active;
    if (*io.mutex!=1 || reg(p+12)!=r.low || reg(p+16)!=r.high) return R::Changed;
    // Prepare only in the still unallocated gap. Hold version and valid count at zero.
    auto *e=p+plan.first;
    for (unsigned i=0;i<sizeof(plan.record);i+=4) {
        uint32_t value=load32(plan.record+i);
        if (i==20) value&=~255u;
        if (i==28) value&=65535u;
        reg(e+i)=value;
    }
    barrier();
    reg(e+28)=load32(plan.record+28);
    barrier();
    reg(e+20)=load32(plan.record+20);
    barrier();
    for (unsigned i=0;i<sizeof(plan.record);i+=4)
        if (reg(e+i)!=load32(plan.record+i)) return R::RecordFailed;
    if (*io.mutex!=1 || reg(p+12)!=r.low || reg(p+16)!=r.high) return R::Changed;
    // Publish the allocation once. Never rewind it after another processor can see it.
    barrier();
    reg(p+12)=plan.next;
    barrier();
    if (reg(p+12)!=plan.next) return R::CommitFailed;
    WpssState after{};
    if (wpssInspect(m,kSmemBytes,after)!=SmemResult::Ok) return R::VerifyFailed;
    r.observed=after.outbound.length;
    if (r.observed!=340 || after.outbound.offset!=s.partition.offset+r.low+16 ||
        after.descriptor.offset!=s.descriptor.offset || after.tx.offset!=s.tx.offset ||
        after.descriptor.length!=32 || after.tx.length!=16384) return R::VerifyFailed;
    return R::Published;
}
}
LinkResult publishWpss(LinkIo io, LinkReport &r) {
    r={};
    using R=LinkResult;
    if (!io.smem || !io.mutex || !io.send ||
        ((uintptr_t(io.smem)|uintptr_t(io.mutex)|uintptr_t(io.send))&3)) return R::InvalidMapping;
    if (__atomic_exchange_n(&busy,1u,__ATOMIC_ACQUIRE)) return R::LocalBusy;
    R status=R::Busy;
    if (*io.mutex==0) {
        *io.mutex=1;
        barrier();
        if (*io.mutex!=1) status=R::LockFailed;
        else {
            barrier();
            status=locked(io,r);
            barrier();
            if (*io.mutex!=1) status=R::OwnershipLost;
            else {
                *io.mutex=0;
                barrier();
                if (*io.mutex==1) status=R::ReleaseFailed;
                else if (status==R::Published) {
                    *io.send=(24u<<16)|2;
                    barrier();
                    r.notified=1;
                }
            }
        }
    }
    __atomic_store_n(&busy,0u,__ATOMIC_RELEASE);
    return status;
}
}

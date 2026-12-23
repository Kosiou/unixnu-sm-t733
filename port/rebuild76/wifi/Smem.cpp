// SM7325 v12 SMEM private partition. Follow Samsung smem.c and qcom_glink_smem.c.
#include "Smem.h"
namespace t733 {
namespace {
using View = const volatile uint8_t *;
constexpr uint32_t toc = kSmemBytes - 4096;
constexpr uint32_t entrySize = 48, headerSize = 32, recordSize = 16;
static uint16_t half(View p) { return uint16_t(p[0]) | uint16_t(p[1]) << 8; }
static uint32_t word(View p) { return half(p) | uint32_t(half(p+2)) << 16; }

SmemResult partition(View mem, SmemRange &part, uint32_t &line) {
    if (word(mem+192) != 1 || word(mem+204)) return SmemResult::Uninitialized;
    if (half(mem+94) != 12) return SmemResult::Version;
    View table = mem+toc;
    uint32_t count = word(table+8);
    if (word(table) != 0x434f5424 || word(table+4) != 1 ||
        count > (4096-headerSize)/entrySize) return SmemResult::Table;
    for (uint32_t i=0; i<count; ++i) {
        View row = table+headerSize+i*entrySize;
        uint32_t hosts = word(row+12);
        if (hosts != 13 && hosts != (13u<<16)) continue;
        uint32_t start = word(row), size = word(row+4);
        if (!start && !size) continue;
        if (part.length || start < 4096 || start >= toc || size < headerSize ||
            size > toc-start || (start|size) % 8) return SmemResult::Table;
        line = word(row+16);
        if (line < 16 || line > 4096 || (line & (line-1))) return SmemResult::Table;
        part = {start,size};
        View p = mem+start;
        if (word(p) != 0x54525024 || word(p+4) != hosts || word(p+8) != size)
            return SmemResult::Partition;
    }
    if (!part.length) return SmemResult::NoPartition;
    return SmemResult::Ok;
}

bool remember(WpssState &s, uint16_t id, uint32_t offset, uint32_t len) {
    SmemRange *slot;
    switch (id) {
    case 617: slot=&s.inbound; break;
    case 616: slot=&s.outbound; break;
    case 478: slot=&s.descriptor; break;
    case 479: slot=&s.tx; break;
    case 480: slot=&s.rx; break;
    default: return true;
    }
    if (slot->length || offset % 4) return false;
    if ((id == 616 || id == 617) && len < 340) return false;
    if (id == 478 && len != 32) return false;
    if ((id == 479 || id == 480) && (len < 16 || len % 8)) return false;
    *slot = {s.partition.offset + offset, len};
    return true;
}

bool scan(View p, WpssState &s, uint32_t lo, uint32_t hi, uint32_t line, bool cached) {
    // Uncached entries grow upward, cached entries grow down from aligned headers.
    while (hi > lo) {
        if (hi-lo < line) return false;
        uint32_t header = cached ? hi-line : lo;
        View e = p+header;
        uint32_t len = word(e+4), padding = half(e+8);
        uint32_t skip = cached ? line : recordSize+half(e+10);
        if (half(e) != 0xa5a5 || padding >= len || skip > hi-lo || len > hi-lo-skip)
            return false;
        uint32_t data = cached ? header-len : lo+skip;
        if (!remember(s,half(e+2),data,len-padding)) return false;
        if (cached) hi=data;
        else lo=data+len;
    }
    return true;
}

bool queued(View d, uint32_t size, uint32_t &used) {
    uint32_t tail=word(d), head=word(d+4);
    if (tail>=size || head>=size || (head|tail)%8) return false;
    used = head>=tail ? head-tail : size-tail+head;
    return true;
}

SmemResult sample(View mem, WpssState &s) {
    uint32_t line=0;
    SmemResult r=partition(mem,s.partition,line);
    if (r!=SmemResult::Ok) return r;
    View p=mem+s.partition.offset;
    uint32_t low=word(p+12), high=word(p+16);
    if (low<headerSize || low>high || high>s.partition.length) return SmemResult::Partition;
    if (!scan(p,s,headerSize,low,recordSize,false) ||
        !scan(p,s,high,s.partition.length,line,true)) return SmemResult::Item;
    if (s.inbound.length) {
        uint8_t local[340];
        View remote=mem+s.inbound.offset;
        for (unsigned i=0;i<sizeof(local);++i) local[i]=remote[i];
        // Version zero can occur before the peer publishes its header.
        if (local[4] && !t733WpssPeer(local,sizeof(local),&s.peer)) return SmemResult::Peer;
    }
    if (s.descriptor.length) {
        View d=mem+s.descriptor.offset;
        if ((s.tx.length && !queued(d,s.tx.length,s.queuedTx)) ||
            (s.rx.length && !queued(d+8,s.rx.length,s.queuedRx))) return SmemResult::Ring;
    }
    return low==word(p+12) && high==word(p+16) ? SmemResult::Ok : SmemResult::Changing;
}
} // namespace

SmemResult wpssInspect(View mem, uint32_t bytes, WpssState &out) {
    out = {};
    if (!mem || bytes!=kSmemBytes) return SmemResult::Unmapped;
    WpssState a{}, b{};
    SmemResult first=sample(mem,a);
#if defined(__aarch64__)
    __asm__ volatile("dmb oshld" ::: "memory");
#endif
    SmemResult second=sample(mem,b);
    if (first!=second) return SmemResult::Changing;
    if (first!=SmemResult::Ok) return first;
    // These structs consist solely of uint32_t fields. Detect changes without advancing FIFOs.
    static_assert(sizeof(WpssState)==19*sizeof(uint32_t), "unexpected padding");
    auto lhs=reinterpret_cast<const unsigned char *>(&a);
    auto rhs=reinterpret_cast<const unsigned char *>(&b);
    for (unsigned i=0;i<sizeof(a);++i) if (lhs[i]!=rhs[i]) return SmemResult::Changing;
    out=b;
    return SmemResult::Ok;
}
} // namespace t733

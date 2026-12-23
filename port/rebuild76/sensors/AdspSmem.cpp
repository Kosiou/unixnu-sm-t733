// SPDX-License-Identifier: BSD-2-Clause-Patent
// SM7325 v12 private partition for AP (0) and ADSP (2). Protocol sources in NOTICE.
#include "AdspSmem.h"

namespace t733::sensors {
namespace {
using View = const volatile uint8_t *;
constexpr uint32_t bytes = 2u << 20, table = bytes - 4096, rowBytes = 48;
constexpr uint32_t header = 32, itemHeader = 16, entries = 16, smpBytes = 20 + entries * 20;
constexpr uint32_t remote = 2, hostToDsp = remote << 16, dspToHost = remote;
constexpr uint32_t advertisedBits = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 7);
struct Region { uint32_t start, size; };
struct Sample {
    Summary info;
    Region in, out, descriptor, tx, rx;
    uint32_t start, hosts, line, low, high;
    uint32_t txRead, txWrite, rxRead, rxWrite;
    uint32_t inCount, outCount, inFlags, outFlags, inFeatures;
};

uint32_t half(View p)
{
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8);
}

uint32_t word(View p)
{
    return half(p) | (half(p + 2) << 16);
}

Observation locate(View memory, Sample &s)
{
    if (word(memory + 192) != 1 || word(memory + 204) || half(memory + 94) != 12)
        return Observation::Header;
    View toc = memory + table;
    const uint32_t count = word(toc + 8);
    if (word(toc) != 0x434f5424 || word(toc + 4) != 1 || count > (4096 - header) / rowBytes)
        return Observation::Table;
    for (uint32_t i = 0; i < count; ++i) {
        View row = toc + header + i * rowBytes;
        const uint32_t hosts = word(row + 12);
        if (hosts != hostToDsp && hosts != dspToHost)
            continue;
        const uint32_t off = word(row), size = word(row + 4), line = word(row + 16);
        if (!off && !size)
            continue;
        if (s.info.bytes || off < 4096 || off >= table || size < header || size > table - off ||
            ((off | size) & 7) || line < itemHeader || line > 4096 || (line & (line - 1)))
            return Observation::Table;
        s.start = off;
        s.info.bytes = size;
        s.hosts = hosts;
        s.line = line;
    }
    if (!s.info.bytes)
        return Observation::Missing;
    // Reject any aliases of the chosen partition, even rows for another peer.
    for (uint32_t i = 0; i < count; ++i) {
        View row = toc + header + i * rowBytes;
        const uint32_t off = word(row), size = word(row + 4);
        if (!size)
            continue;
        if (off > bytes || size > bytes - off)
            return Observation::Table;
        if (off == s.start && size == s.info.bytes && word(row + 12) == s.hosts)
            continue; // locate has already rejected a second matching row.
        if (off < s.start + s.info.bytes && uint64_t(off) + size > s.start)
            return Observation::Table;
    }
    return Observation::Ok;
}

bool remember(Sample &s, uint32_t id, uint32_t offset, uint32_t size)
{
    Region *region;
    switch (id) {
        case 443: region = &s.in; break;
        case 429: region = &s.out; break;
        case 478: region = &s.descriptor; break;
        case 479: region = &s.tx; break;
        case 480: region = &s.rx; break;
        default: return true;
    }
    if (region->size || (offset & 3))
        return false;
    if ((id == 443 || id == 429) && size != smpBytes)
        return false;
    if (id == 478 && size != 32)
        return false;
    if ((id == 479 || id == 480) && (size < 16 || (size & 7)))
        return false;
    *region = {offset, size};
    return true;
}

bool walk(View p, Sample &s, uint32_t lo, uint32_t hi, bool cached)
{
    // The two heaps grow towards each other. Never read from the free gap.
    while (lo < hi) {
        const uint32_t span = hi - lo;
        if (span < (cached ? s.line : itemHeader))
            return false;
        View record = p + (cached ? hi - s.line : lo);
        const uint32_t len = word(record + 4), pad = half(record + 8);
        const uint32_t skip = cached ? s.line : itemHeader + half(record + 10);
        if (half(record) != 0xa5a5 || len <= pad || skip > span || len > span - skip)
            return false;
        const uint32_t data = cached ? hi - skip - len : lo + skip;
        if (!remember(s, half(record + 2), data, len - pad))
            return false;
        if (cached)
            hi = data;
        else
            lo = data + len;
    }
    return lo == hi;
}

template<unsigned N>
bool named(View p, const char (&name)[N])
{
    static_assert(N <= 16);
    for (uint32_t i = 0; i < N; ++i)
        if (p[i] != uint8_t(name[i]))
            return false;
    return true;
}

bool channel(View p, Sample &s, bool inbound)
{
    const Region &item = inbound ? s.in : s.out;
    if (!item.size)
        return true;
    View v = p + item.start;
    if (v[4] == 0)
        return true; // Allocated, version not published. Ignore the remaining contents.
    const uint32_t count = half(v + 14);
    if (v[4] != 1 || word(v) != 0x504d5324 || half(v + 12) != entries ||
        word(v + 8) != (inbound ? dspToHost : hostToDsp) || count > entries)
        return false;
    const uint32_t bit = inbound ? 1 : 2;
    s.info.published |= bit;
    if (inbound) s.inFeatures = word(v + 4) >> 8;
    (inbound ? s.inCount : s.outCount) = count;
    (inbound ? s.inFlags : s.outFlags) = word(v + 16);
    for (uint32_t index = 0; index < count; ++index) {
        View entry = v + 20 + index * 20;
        if (!(inbound ? named(entry, "slave-kernel") : named(entry, "master-kernel")))
            continue;
        if (s.info.kernels & bit)
            return false;
        s.info.kernels |= bit;
        if (inbound)
            s.info.inboundBits = word(entry + 16) & advertisedBits;
        else
            s.info.outboundBits = word(entry + 16) & 1;
    }
    return true;
}

bool ring(View d, uint32_t size, uint32_t &tail, uint32_t &head, uint32_t &pending)
{
    tail = word(d);
    head = word(d + 4);
    if (!size)
        return !tail && !head;
    if (tail >= size || head >= size || ((tail | head) & 7))
        return false;
    pending = head >= tail ? head - tail : size - tail + head;
    return true;
}

Observation sample(View memory, Sample &s)
{
    const Observation result = locate(memory, s);
    if (result != Observation::Ok)
        return result;
    View p = memory + s.start;
    s.low = word(p + 12);
    s.high = word(p + 16);
    if (word(p) != 0x54525024 || word(p + 4) != s.hosts || word(p + 8) != s.info.bytes ||
        s.low < header || s.low > s.high || s.high > s.info.bytes)
        return Observation::Partition;
    if (!walk(p, s, header, s.low, false) || !walk(p, s, s.high, s.info.bytes, true))
        return Observation::Allocation;
    if (!channel(p, s, true) || !channel(p, s, false))
        return Observation::Smp2p;
    s.info.inbound = s.in.size;
    s.info.outbound = s.out.size;
    s.info.descriptor = s.descriptor.size;
    s.info.tx = s.tx.size;
    s.info.rx = s.rx.size;
    if (s.descriptor.size) {
        View d = p + s.descriptor.start;
        if (!ring(d, s.tx.size, s.txRead, s.txWrite, s.info.txPending) ||
            !ring(d + 8, s.rx.size, s.rxRead, s.rxWrite, s.info.rxPending))
            return Observation::Ring;
    }
    if (word(p + 12) != s.low || word(p + 16) != s.high)
        return Observation::Changing;
    return Observation::Ok;
}
Observation stable(View memory, uint32_t length, Sample &out)
{
    if (!memory || length != bytes)
        return Observation::Unmapped;
    Sample a{}, b{};
    const auto first = sample(memory, a);
    __asm__ volatile("dmb oshld" ::: "memory");
    const auto second = sample(memory, b);
    if (first != second)
        return Observation::Changing;
    if (first != Observation::Ok)
        return first;
    static_assert(sizeof(Sample) == (12 + 10 + 5 + 9) * sizeof(uint32_t));
    const auto *lhs = reinterpret_cast<const unsigned char *>(&a);
    const auto *rhs = reinterpret_cast<const unsigned char *>(&b);
    for (unsigned i = 0; i < sizeof(Sample); ++i)
        if (lhs[i] != rhs[i])
            return Observation::Changing;
    out = b;
    return Observation::Ok;
}
} // namespace

Observation inspectAdsp(View memory, uint32_t length, Summary &summary)
{
    Sample s {};
    const auto rc = stable(memory, length, s);
    summary = s.info;
    return rc;
}

bool planAdsp(View memory, uint32_t length, OutboundPlan &out)
{
    out = {};
    Sample s {};
    // SMEM v12, 16-byte item header, 340-byte SMP2P entry rounded up to 344.
    if (stable(memory, length, s) != Observation::Ok || s.info.bytes != 196608 ||
        s.in.size || s.out.size || s.rx.size || s.descriptor.size != 32 || s.tx.size != 16384 ||
        s.txRead || s.txWrite || s.rxRead || s.rxWrite || (s.low | s.high) & 7 ||
        s.high - s.low < itemHeader + 344) return false;
    const auto clear = [&](Region r) {
        return r.start >= header + itemHeader && !(r.start & 7) && r.start < s.info.bytes &&
               r.size <= s.info.bytes - r.start && (r.start + r.size <= s.low || r.start >= s.high);
    };
    if (!clear(s.descriptor) || !clear(s.tx) ||
        (s.descriptor.start < s.tx.start + s.tx.size && s.tx.start < s.descriptor.start + s.descriptor.size))
        return false;
    out = {s.start, s.low, s.high, s.descriptor.start, s.tx.start};
    return true;
}

namespace {
constexpr uint32_t stored = (smpBytes + 7u) & ~7u, extent = itemHeader + stored;
constexpr uint32_t signal = (3u << 16) | 2u;
static_assert(smpBytes == 340 && stored == 344 && extent == 360);

inline void barrier()
{
    __asm__ volatile("dsb sy" ::: "memory");
}

inline volatile uint32_t &cell(volatile uint8_t *p)
{
    return *reinterpret_cast<volatile uint32_t *>(p);
}

struct Record {
    uint32_t words[extent / 4] {};

    template<unsigned N>
    void entry(uint32_t index, const char (&name)[N], uint32_t value)
    {
        static_assert(N <= 16);
        auto *slot = words + (itemHeader + 20 + index * 20) / 4;
        for (unsigned i = 0; i < N; ++i)
            slot[i / 4] |= uint32_t(uint8_t(name[i])) << ((i % 4) * 8);
        slot[4] = value;
    }

    void prepare()
    {
        words[0] = (429u << 16) | 0xa5a5;
        words[1] = stored;
        words[2] = stored - smpBytes;
        words[4] = 0x504d5324;
        words[5] = 1u << 8; // SSR_ACK feature, version 0 until populated
        words[6] = hostToDsp;
        words[7] = entries;
        entry(0, "master-kernel", 0);
        entry(1, "sleepstate", 1u << 12);
    }

    bool matches(const volatile uint32_t *p) const
    {
        for (unsigned i = 0; i < extent / 4; ++i)
            if (p[i] != words[i]) return false;
        return true;
    }
};

bool unchanged(const OutboundPlan &a, const OutboundPlan &b)
{
    return a.base == b.base && a.low == b.low && a.high == b.high &&
           a.descriptor == b.descriptor && a.tx == b.tx;
}

Publication::Result publishLocked(AdspBus bus, const OutboundPlan &expected, Publication &r)
{
    using R = Publication;
    OutboundPlan plan {};
    if (!planAdsp(bus.smem, bytes, plan) || !unchanged(plan, expected))
        return R::Stale;
    auto *part = bus.smem + plan.base;
    auto *item = reinterpret_cast<volatile uint32_t *>(part + plan.low);
    uint32_t reserved[4] {};
    for (unsigned i = 0; i < 4; ++i)
        reserved[i] = cell(part + plan.descriptor + 16 + i * 4);
    const auto same = [&](unsigned low) {
        if (*bus.mutex != 1 || cell(part + 12) != low || cell(part + 16) != plan.high)
            return false;
        for (unsigned i = 0; i < 4; ++i) {
            if (cell(part + plan.descriptor + i * 4) ||
                cell(part + plan.descriptor + 16 + i * 4) != reserved[i]) return false;
        }
        return true;
    };
    Record wire {};
    wire.prepare();
    if (!same(plan.low)) return R::Stale;
    for (unsigned i = 0; i < extent / 4; ++i)
        item[i] = wire.words[i];
    barrier();
    if (!wire.matches(item) || !same(plan.low)) return R::Prepare;

    // Publish populated names, then version. The item is still invisible
    // to the v12 allocator until the single low-boundary store below.
    wire.words[7] |= 2u << 16;
    item[7] = wire.words[7];
    barrier();
    wire.words[5] |= 1;
    item[5] = wire.words[5];
    barrier();
    if (!wire.matches(item) || !planAdsp(bus.smem, bytes, plan) ||
        !unchanged(plan, expected) || !same(expected.low)) return R::Changed;
    barrier();
    const uint32_t next = plan.low + extent;
    cell(part + 12) = next;
    barrier();
    r.committed = 1;
    if (!same(next)) return R::Commit;
    Sample s {};
    if (stable(bus.smem, bytes, s) != Observation::Ok) return R::Readback;
    r.observed = s.info.outbound;
    r.published = s.info.published;
    r.kernels = s.info.kernels;
    if (s.start != plan.base || s.info.bytes != 196608 || s.low != next || s.high != plan.high ||
        s.descriptor.start != plan.descriptor || s.tx.start != plan.tx ||
        s.info.descriptor != 32 || s.info.tx != 16384 || s.in.size || s.rx.size ||
        s.txRead || s.txWrite || s.rxRead || s.rxWrite || s.out.start != plan.low + itemHeader ||
        r.observed != smpBytes || r.published != 2 || r.kernels != 2 || s.outCount != 2 ||
        s.outFlags || s.info.outboundBits || !wire.matches(item) || !same(next)) return R::Readback;
    r.confirmed = 1;
    return R::Ok;
}
} // namespace

extern "C" Publication::Result t733_adsp_publish(AdspBus bus, const OutboundPlan *plan,
                                                  Publication *report)
{
    using R = Publication;
    if (!report) return R::Invalid;
    auto &r = *report;
    r = {};
    r.released = true;
    if (!plan || !bus.smem || !bus.mutex || !bus.send || (uintptr_t(bus.smem) & 4095) ||
        (uintptr_t(bus.mutex) & 4095) || (uintptr_t(bus.send) & 4095) != 12)
        return R::Invalid;
    static unsigned called;
    if (__atomic_exchange_n(&called, 1u, __ATOMIC_ACQ_REL)) return R::Used;
    // Lock 3 is shared with the other SMEM owners. Do not queue or spin.
    if (*bus.mutex) return R::Busy;
    *bus.mutex = 1;
    barrier();
    if (*bus.mutex != 1) return R::NotAcquired;
    r.acquired = 1;
    r.released = false;
    barrier();
    const auto result = publishLocked(bus, *plan, r);
    barrier();
    if (*bus.mutex != 1) return R::Owner;
    *bus.mutex = 0;
    barrier();
    if (*bus.mutex == 1) return R::Unlock;
    r.released = true;
    if (result == R::Ok) {
        barrier();
        *bus.send = signal;
        barrier();
        r.notified = 1;
    }
    return result;
}

// The peer allocates new items beyond our record or in the cached heap.
// It is never allowed to change AP-owned names, values, or the item header.
bool Endpoint::owned() const
{
    if (!bus.smem || !bus.send || (uintptr_t(bus.smem) & 4095) ||
        (uintptr_t(bus.send) & 4095) != 12 ||
        plan.base < 4096 || plan.base > table - 196608 || plan.high > 196608 ||
        plan.low < header || plan.low > plan.high || extent > plan.high - plan.low ||
        ((plan.base | plan.low | plan.high) & 7)) return false;
    Sample s {};
    if (locate(bus.smem, s) != Observation::Ok || s.start != plan.base || s.info.bytes != 196608)
        return false;
    auto *p = bus.smem + s.start;
    const auto lo = cell(p+12), hi = cell(p+16);
    if (cell(p) != 0x54525024 || cell(p+4) != s.hosts || cell(p+8) != 196608 ||
        lo < plan.low + extent || lo > hi || hi > plan.high) return false;
    Record expected {};
    expected.prepare();
    expected.words[5] = 1 | (feature << 8);
    expected.words[7] |= 2u << 16;
    expected.words[8] = ack << 1;
    expected.words[13] = stop;
    return expected.matches(reinterpret_cast<volatile uint32_t *>(p + plan.low));
}

bool Endpoint::attach(AdspBus io, const OutboundPlan &expected, const Publication &pub)
{
    if (bus.smem || !pub.acquired || !pub.committed || !pub.confirmed || !pub.released ||
        !pub.notified || pub.observed != smpBytes || pub.kernels != 2 || pub.published != 2)
        return false;
    bus = io;
    plan = expected;
    return idle();
}

bool Endpoint::idle() const
{
    Sample s {};
    return !negotiated && owned() && stable(bus.smem, bytes, s) == Observation::Ok &&
           s.start == plan.base && s.low == plan.low + extent && s.high == plan.high &&
           s.out.start == plan.low + itemHeader && s.info.published == 2 && s.info.kernels == 2 &&
           s.descriptor.start == plan.descriptor && s.tx.start == plan.tx &&
           s.descriptor.size == 32 && s.tx.size == 16384 && !s.in.size && !s.rx.size &&
           !s.txRead && !s.txWrite && !s.rxRead && !s.rxWrite && owned();
}

bool Endpoint::update(uint32_t index, uint32_t value)
{
    if (!owned()) return false;
    uint32_t wanted;
    switch (index) {
        case 5: // Negotiate only the SSR_ACK feature, before any restart.
            if (value || negotiated || !feature) return false;
            feature = 0;
            wanted = 1;
            break;
        case 8:
            if (!negotiated || !feature || value > 1 || ack == value || restarts) return false;
            ack = value;
            ++restarts;
            wanted = ack << 1;
            break;
        case 13:
            // A stop during startup can precede the first inbound entry.
            // Only the AP owns this bit, independently of SSR negotiation.
            if (value > 1 || value == stop) return false;
            stop = value;
            wanted = stop;
            break;
        default: return false;
    }
    auto &field = cell(bus.smem + plan.base + plan.low + 4*index);
    barrier();
    field = wanted;
    barrier();
    if (field != wanted || !owned()) return false;
    *bus.send = signal;
    barrier();
    ++kicks;
    return true;
}

Observation Endpoint::poll(Peer &peer, PipeView *pipe)
{
    using O = Observation;
    peer = {};
    if (pipe) *pipe = {};
    if (!owned()) return O::Smp2p;
    Sample s {};
    const auto status = stable(bus.smem, bytes, s);
    if (status != O::Ok) return status;
    if (s.start != plan.base || s.info.bytes != 196608 || s.low < plan.low + extent ||
        s.high > plan.high || s.descriptor.start != plan.descriptor || s.tx.start != plan.tx ||
        s.descriptor.size != 32 || s.tx.size != 16384 || s.out.start != plan.low + itemHeader ||
        s.out.size != smpBytes || s.outCount != 2 || (s.info.published & s.info.kernels & 2) != 2 ||
        s.outFlags != (ack << 1) || s.info.outboundBits != stop ||
        (inbound && inbound != s.in.start) || (rx && rx != s.rx.start) || !owned()) return O::Partition;
    if ((rx && rxBytes != s.rx.size) || (!pipe && (s.txRead || s.txWrite || s.rxRead)))
        return O::Ring;
    if (s.in.size) inbound = s.in.start;
    if (s.rx.size) {
        rx = s.rx.start;
        rxBytes = s.rx.size;
    }
    peer = {s.in.size, s.rx.size, s.info.rxPending, s.info.published, s.info.kernels,
            s.info.inboundBits, s.inFlags, s.inFeatures & 1};
    if (!(s.info.published & 1)) return negotiated ? O::Smp2p : O::Ok;
    if (s.inFlags & ~3u) return O::Smp2p;
    if (!negotiated) {
        if (!peer.features && !update(5, 0)) return O::Smp2p;
        negotiated = 1;
    }
    if (feature != peer.features) return O::Smp2p;
    if (feature && (peer.flags & 1) != ack && !update(8, peer.flags & 1)) return O::Smp2p;
    if (stop && (peer.kernels & 1) && (peer.bits & 8)) response = 1;
    if (pipe && !stop && !response && peer.kernels == 3 && (peer.bits & 0x8b) == 2 &&
        s.rx.size >= 32 && !((s.tx.start | s.rx.start | s.descriptor.start) & 7)) {
        // walk() accepted only distinct SMEM records from the same pair
        // of disjoint heaps. Require the complete extents again here.
        const auto allocated = [&](Region r) {
            return r.start >= header && r.start < s.info.bytes && r.size <= s.info.bytes-r.start &&
                   (r.start+r.size <= s.low || r.start >= s.high);
        };
        if (allocated(s.tx) && allocated(s.rx) && allocated(s.descriptor)) {
            auto *part = bus.smem + plan.base;
            *pipe = {&cell(part + s.descriptor.start), &cell(part + s.tx.start),
                     &cell(part + s.rx.start), s.rx.size, s.txRead, s.txWrite, s.rxRead, s.rxWrite};
        }
    }
    return O::Ok;
}

bool Endpoint::requestStop()
{
    // The serving loop already has a stable sample in the normal case.
    // A concurrent change of the GLINK queue must not suppress the AP
    // shutdown request. update() revalidates ownership before writing.
    return !stop && !response && update(13, 1);
}

bool Endpoint::clearStop()
{
    return stop == 1 && update(13, 0);
}
} // namespace t733::sensors

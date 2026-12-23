// SPDX-License-Identifier: BSD-2-Clause-Patent
// T733 LPASS GLINK. Only the validated AP FIFO indices may be advanced.
#pragma once
#include "AdspSmem.h"

namespace t733::sensors {
struct AdspQueue {
    static constexpr uint32_t txBytes = 16384, reserve = 16;
    static constexpr uint32_t ipcc = 3u << 16; // LPASS, GLINK signal 0
    struct Port {
        const PipeView &v;
        static void fence() { __asm__ volatile("dsb sy" ::: "memory"); }
        static unsigned distance(unsigned from, unsigned to, unsigned size)
        {
            return to >= from ? to - from : size - from + to;
        }
        unsigned incoming() const { return distance(v.rxRead, v.rxWrite, v.rxBytes); }
        unsigned outgoing() const { return distance(v.txRead, v.txWrite, txBytes); }
        bool stable() const
        {
            fence();
            const auto *d = v.descriptor;
            return d[0] == v.txRead && d[1] == v.txWrite &&
                   d[2] == v.rxRead && d[3] == v.rxWrite;
        }
        // Offset in bytes relative to the current RX tail. Use the peer's
        // actual allocation size. No assumption about a power of two.
        uint32_t word(unsigned offset) const
        {
            unsigned pos = v.rxRead + offset;
            if (pos >= v.rxBytes) pos -= v.rxBytes;
            return v.rx[pos / 4];
        }
        bool matches(const uint32_t *words, unsigned count, unsigned offset = 0) const
        {
            if ((offset & 3) || offset > incoming() || count > (incoming() - offset) / 4) return false;
            fence();
            for (unsigned i = 0; i < count; ++i)
                if (word(offset + i*4) != words[i]) return false;
            return stable();
        }
    };

    unsigned head = 0, tail = 0, consumed = 0, rxBytes = 0;
    unsigned kicks = 0;
    int rc = 0;

    bool fail(int error)
    {
        if (!rc) rc = error;
        return false;
    }

    bool valid(const Endpoint &owner, const PipeView &v) const
    {
        if (!v.descriptor || !v.tx || !v.rx || v.rxBytes < 32 || v.rxBytes > 196608 ||
            v.rxBytes != owner.rxBytes || (rxBytes && rxBytes != v.rxBytes) ||
            (v.rxBytes | v.txRead | v.txWrite | v.rxRead | v.rxWrite) & 7 ||
            v.txWrite >= txBytes || v.txRead >= txBytes ||
            v.rxWrite >= v.rxBytes || v.rxRead >= v.rxBytes ||
            v.txWrite != head || v.rxRead != tail || owner.stop || owner.response ||
            !owner.negotiated || !owner.owned()) return false;
        const auto *part = owner.bus.smem + owner.plan.base;
        return part + owner.plan.descriptor == reinterpret_cast<const volatile uint8_t *>(v.descriptor) &&
               part + owner.plan.tx == reinterpret_cast<const volatile uint8_t *>(v.tx) &&
               part + owner.rx == reinterpret_cast<const volatile uint8_t *>(v.rx) &&
               Port::distance(consumed, v.txRead, txBytes) <= Port::distance(consumed, head, txBytes);
    }

    // Verify the staged words before publishing either index. A standalone
    // local command need not consume a record. A read notification may
    // request a kick without any outgoing bytes.
    bool publish(const Endpoint &owner, const Port &port, const uint32_t *in,
                 unsigned n, const uint32_t *out, unsigned count, bool notify = false)
    {
        const auto &v = port.v;
        if ((n | count) & 1 || (!n && !count) || (n && !in) || (count && !out) ||
            n > port.incoming()/4 ||
            port.outgoing() > txBytes-reserve || count > (txBytes-reserve-port.outgoing())/4 ||
            !valid(owner, v) || !port.matches(in, n)) return fail(-21);
        for (unsigned i = 0; i < count; ++i) v.tx[((head/4)+i) % (txBytes/4)] = out[i];
        Port::fence();
        for (unsigned i = 0; i < count; ++i)
            if (v.tx[((head/4)+i) % (txBytes/4)] != out[i]) return fail(-22);
        if (!valid(owner, v) || !port.matches(in, n)) return fail(-23);
        if (n) {
            tail = (tail + 4*n) % rxBytes;
            v.descriptor[2] = tail;
            Port::fence();
            if (v.descriptor[2] != tail || v.descriptor[1] != head) return fail(-24);
        }
        if (count) {
            head = (head + 4*count) % txBytes;
            v.descriptor[1] = head;
            Port::fence();
            if (v.descriptor[1] != head) return fail(-25);
        }
        if (count || notify) {
            *owner.bus.send = ipcc;
            Port::fence();
            ++kicks;
        }
        return true;
    }

};

struct AdspLink : AdspQueue {
    unsigned polls = 0, changed = 0, sent = 0, ack = 0, drained = 0;
    unsigned first = 0, version = 0, features = 0, selected = 0;
    unsigned opens = 0, router = 0, flags = 0, next = 0, peak = 0;

    bool negotiated() const { return sent && ack && drained && !rc; }
    bool inspect(const Endpoint &owner, const PipeView &v)
    {
        ++polls;
        if (rc || !v.descriptor) return !rc;
        if (!valid(owner, v)) return fail(-26);
        Port port{v};
        if (!port.stable()) { ++changed; return true; }
        rxBytes = v.rxBytes;
        consumed = v.txRead;
        const unsigned pending = port.incoming();
        if (pending > rxBytes-reserve || port.outgoing() > txBytes-reserve) return fail(-27);
        if (pending > peak) peak = pending;
        if (!sent) {
            if (!pending) return true;
            const uint32_t in[] = {port.word(0), port.word(4)};
            if (!port.matches(in, 2)) { ++changed; return true; }
            first = in[0] & 0xffff;
            version = in[0] >> 16;
            if (first || version != 1 || head || tail || consumed) return fail(-28);
            features = in[1];
            selected = features & 1; // intent reuse only
            const uint32_t out[] = {0x10000, selected, 0x10001, selected};
            if (!publish(owner, port, in, 2, out, 4)) return false;
            sent = 1;
            return true;
        }
        drained = consumed == head;
        if (!pending) return true;
        return observeOpens(owner, port);
    }

    // Inspect complete OPEN controls without accepting a channel. Ignore
    // padding and do not retain unrecognized names or any data records.
    template<unsigned N>
    static bool named(const uint32_t *words, unsigned count, const char (&name)[N])
    {
        if (count != N) return false;
        for (unsigned i = 0; i < N; ++i)
            if (uint8_t(words[i/4] >> (i%4*8)) != uint8_t(name[i])) return false;
        return true;
    }

    bool observeOpens(const Endpoint &owner, const Port &port)
    {
        const unsigned end = port.incoming();
        uint32_t ids[32] {};
        unsigned seen = 0, mask = 0, remote = 0, got = tail == 16, offset = 0, last = 0;
        while (offset + 8 <= end && seen < 32) {
            const uint32_t header[] = {port.word(offset), port.word(offset+4)};
            if (!port.matches(header, 2, offset)) { ++changed; return true; }
            const unsigned cmd = header[0] & 65535, id = header[0] >> 16, arg = header[1];
            if (cmd == 1) {
                if (got || id != 1 || arg != selected) return fail(-29);
                if (!offset) {
                    if (!publish(owner, port, header, 2, nullptr, 0)) return false;
                    ack = 1;
                    return true;
                }
                got = 1;
                offset += 8;
                continue;
            }
            if (cmd != 2) { last = cmd; break; }
            if (!arg || arg > 32) return fail(-30);
            const unsigned size = (arg + 7) & ~7u;
            if (8 + size > end - offset) { ++changed; return true; }
            uint32_t name[8] {};
            for (unsigned i = 0; i < size/4; ++i)
                name[i] = port.word(offset + 8 + i*4);
            if (!port.matches(name, size/4, offset+8) || !port.matches(header, 2, offset)) {
                ++changed;
                return true;
            }
            for (unsigned i = 0; i < arg; ++i) {
                const uint8_t c = name[i/4] >> (i%4*8);
                if ((i+1 == arg) != (c == 0)) return fail(-31);
            }
            for (unsigned i = 0; i < seen; ++i) if (id == ids[i]) return fail(-32);
            ids[seen++] = id;
            if (named(name, arg, "IPCRTR")) {
                if (mask & 1) return fail(-33);
                mask |= 1;
                remote = id;
            } else if (named(name, arg, "glink_ssr")) mask |= 2;
            else if (named(name, arg, "apr_apps2")) mask |= 4;
            else if (named(name, arg, "PMIC_RTR_ADSP_APPS")) mask |= 8;
            else if (named(name, arg, "PMIC_LOGS_ADSP_APPS")) mask |= 16;
            else if (named(name, arg, "fastrpcglink-apps-dsp")) mask |= 64;
            else if (named(name, arg, "apr_audio_svc")) mask |= 128;
            else mask |= 32;
            offset += 8 + size;
        }
        if (!port.stable()) { ++changed; return true; }
        if ((ack && !got) || seen < opens || (flags & ~mask) ||
            ((flags & 1) && remote != router)) return fail(-34);
        ack = got;
        opens = seen;
        router = remote;
        flags = mask;
        next = last;
        return true;
    }
};
} // namespace t733::sensors

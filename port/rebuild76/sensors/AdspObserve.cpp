// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "AdspSmem.h"
#include <pexpert/pexpert.h>
#include <libkern/libkern.h>

namespace {
using View = const volatile uint8_t *;
unsigned half(View b) { return unsigned(b[0]) | (unsigned(b[1]) << 8); }
unsigned word(View b) { return half(b) | (half(b + 2) << 16); }

struct Arc {
    unsigned address, count, selector;
    uint16_t values[16];
    bool same(const Arc &b) const
    {
        if (address != b.address || count != b.count || selector != b.selector) return false;
        for (unsigned i = 0; i < count; ++i)
            if (values[i] != b.values[i]) return false;
        return true;
    }
};
struct Rails { Arc cx, mx; };

// cmd-db 0x80860000, already validated and mapped read-only by the board.
// These are LPI ARC entries, distinct from the cx.lvl and mx.lvl used by WLAN.
unsigned readRails(View p, unsigned size, Rails &result)
{
    constexpr unsigned data = 144, minimum = 384;
    if (!p || size != 0x20000 || word(p + 4) != 0x0c0330db) return 1;
    for (unsigned h = 8; h < 136; h += 16) {
        const unsigned slave = half(p + h);
        if (!slave) break;
        if (slave != 3) continue;
        const unsigned first = data + half(p + h + 2), aux = data + half(p + h + 4);
        const unsigned n = half(p + h + 6);
        if (first > size || n > (size - first) / 24 || aux > size) return 2;
        for (unsigned i = 0; i < n; ++i) {
            View e = p + first + i * 24;
            // Match all eight bytes, including the NUL.
            const unsigned id = word(e);
            const unsigned address = word(e + 16);
            const bool suffix = word(e + 4) == 0x006c766c;
            if (((address & ~3u) == 0x30030 && (!suffix || id != 0x2e78636c)) ||
                ((address & ~3u) == 0x30040 && (!suffix || id != 0x2e786d6c))) return 6;
            if (!suffix) continue;
            Arc *a = id == 0x2e78636c ? &result.cx : id == 0x2e786d6c ? &result.mx : nullptr;
            if (!a) continue;
            const unsigned len = half(e + 20), base = aux + half(e + 22);
            if (a->address || address >> 16 != 3 || (address & 3) || !len ||
                len > 32 || (len & 1) || base > size || len > size - base) return 3;
            a->address = address;
            bool padded = false, found = false;
            for (unsigned j = 0; j < len / 2; ++j) {
                const unsigned value = half(p + base + 2 * j);
                if (j && !value) { padded = true; continue; }
                if (padded || (j && value < a->values[j-1])) return 4;
                a->values[j] = uint16_t(value);
                ++a->count;
                if (!found && value >= minimum) {
                    a->selector = j;
                    found = true;
                }
            }
            if (!found) return 5;
        }
    }
    if (!result.cx.address || !result.mx.address || result.cx.address == result.mx.address) return 6;
    return 0;
}
} // namespace

extern "C" bool t733_adsp_resources(View database, uint32_t length)
{
    unsigned option = 0;
    static unsigned once;
    if (!PE_parse_boot_argn("t733-adsp-info", &option, sizeof(option)) || option < 1 || option > 16 ||
        __atomic_exchange_n(&once, 1u, __ATOMIC_ACQ_REL)) return false;
    Rails a {}, b {};
    unsigned rc = readRails(database, length, a);
    if (!rc) rc = readRails(database, length, b);
    if (!rc && (!a.cx.same(b.cx) || !a.mx.same(b.mx))) rc = 7;
    if (rc) {
        printf("T733 ADSP arc rc=%u\n", rc);
        return false;
    }
    printf("T733 ADSP arc rc=0 lcx=%x/%u/%u/%u lmx=%x/%u/%u/%u\n",
           a.cx.address, a.cx.count, a.cx.selector, unsigned(a.cx.values[a.cx.selector]),
           a.mx.address, a.mx.count, a.mx.selector, unsigned(a.mx.values[a.mx.selector]));
    return option >= 2 && a.cx.address == 0x30030 && a.mx.address == 0x30040 &&
           a.cx.count == 7 && a.mx.count == 7 && a.cx.selector == 6 && a.mx.selector == 6 &&
           a.cx.values[6] == 384 && a.mx.values[6] == 384;
}

// The caller must hold the existing SMEM mapping. No second mapping,
// worker, IRQ, bus or power operations. Failure is diagnostic only.
extern "C" bool t733_adsp_observe(uint64_t physical, const volatile uint8_t *memory,
                                 uint32_t length)
{
    unsigned option = 0;
    if (!PE_parse_boot_argn("t733-adsp-info", &option, sizeof(option)) || option < 1 || option > 16 ||
        physical != 0x80900000ULL || !memory || length != 0x200000 ||
        (reinterpret_cast<uintptr_t>(memory) & 4095))
        return false;
    static unsigned once;
    if (__atomic_exchange_n(&once, 1u, __ATOMIC_ACQ_REL))
        return false;
    t733::sensors::Summary s{};
    const auto result = t733::sensors::inspectAdsp(memory, length, s);
    printf("T733 ADSP meta status=%u bytes=%u in=%u out=%u desc=%u tx=%u rx=%u pending=%u/%u published=%u kernels=%u slave=%x master=%x\n",
           unsigned(result), s.bytes, s.inbound, s.outbound, s.descriptor, s.tx, s.rx,
           s.txPending, s.rxPending, s.published, s.kernels, s.inboundBits, s.outboundBits);
    return option >= 2 && result == t733::sensors::Observation::Ok && s.bytes == 196608 &&
           !s.inbound && !s.outbound && s.descriptor == 32 && s.tx == 16384 && !s.rx &&
           !s.txPending && !s.rxPending && !s.published && !s.kernels;
}

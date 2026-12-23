// SPDX-License-Identifier: BSD-2-Clause-Patent
// Bind active requests to the live command database before accessing the TCS.
#pragma once
#include <stdint.h>

namespace t733::bluetooth {
struct Binding {
    unsigned address[6], count[6];

    unsigned resolve(const volatile uint8_t *p, unsigned size)
    {
        if (!p || size != 0x20000) return 1;
        auto half = [p](unsigned n) { return unsigned(p[n]) | (unsigned(p[n+1]) << 8); };
        auto word = [&](unsigned n) { return half(n) | (half(n+2) << 16); };
        if (word(4) != 0x0c0330db) return 1;
        constexpr char names[6][8] = {"smpb1", "smpb7", "smpb8", "ldob19", "smpc1", "ldoc11"};
        // The three shared rails must be exactly those validated by WLAN.
        constexpr unsigned shared[] = {0x40000, 0x40100, 0x40200};
        for (unsigned pass = 0; pass < 2; ++pass) {
            for (unsigned h = 8; h < 136 && half(h); h += 16) {
                const unsigned slave = half(h), first = 144 + half(h+2), n = half(h+6);
                if (first > size || n > (size - first) / 24) return 2;
                for (unsigned j = 0; j < n; ++j) {
                    const unsigned e = first + j*24, addr = word(e+16);
                    for (unsigned k = 0; k < 6; ++k) {
                        bool match = true;
                        for (unsigned c = 0; c < 8; ++c) {
                            if (p[e+c] != uint8_t(names[k][c])) { match = false; break; }
                        }
                        if (!pass && match) {
                            if (slave != 4 || (addr >> 16) != 4 || (addr & 15) ||
                                (count[k] && address[k] != addr) || (k < 3 && shared[k] != addr)) return 3;
                            address[k] = addr;
                            ++count[k];
                        }
                        if (pass && !match && address[k] && (addr & ~15u) == address[k]) return 4;
                    }
                }
            }
        }
        for (unsigned i = 0; i < 6; ++i) if (!count[i]) return 5;
        return 0;
    }
};

inline bool resources(const volatile uint8_t *p, unsigned size)
{
    Binding a {}, b {};
    unsigned rc = a.resolve(p, size);
    if (!rc) rc = b.resolve(p, size);
    for (unsigned i = 0; !rc && i < 6; ++i)
        if (a.address[i] != b.address[i] || a.count[i] != b.count[i]) rc = 6;
    if (rc) {
        printf("T733 BTPM: rc=%u\n", rc);
        return false;
    }
    printf("T733 BTPM: rc=0 shared=%u/%u/%u io=%x/%u ipa=%x/%u asd=%x/%u\n",
           a.count[0], a.count[1], a.count[2], a.address[3], a.count[3],
           a.address[4], a.count[4], a.address[5], a.count[5]);
    return a.address[3] == 0x42200 && a.address[4] == 0x42700 && a.address[5] == 0x41400 &&
           a.count[0] == 2 && a.count[1] == 2 && a.count[2] == 2 &&
           a.count[3] == 1 && a.count[4] == 1 && a.count[5] == 1;
}

// The serving WLAN worker owns TCS1. Its guard and raise writes have
// completed in positions 6..8 and 3..5. Reuse only 3..5. Before each
// target read, the same slot must report a current nonzero reference.
// Reserve 0..2 for WLAN restoration
// and 9..15 for the pen. Never issue a command on the GPU bank.
namespace supply {
constexpr unsigned message = 0x108;
constexpr unsigned target[] = {
    0x42200, 0x42204, 0x42700, 0x42704, 0x41400, 0x41404,
    0x42208, 0x41408, 0x40208, 0x40000, 0x40100, 0x40200, 0x40004, 0x40104, 0x40204
};
constexpr unsigned count = sizeof(target)/sizeof(target[0]);
static_assert(!(message & (1u << 16)) && count == 15 && pen::gateAddress == 0x41500);
constexpr unsigned penWord = 0x80000000u | 3300;
constexpr unsigned position(unsigned index)
{
    return index < 6 ? (index >> 1) : index % 3;
}

template<class IO> bool idle(IO &io)
{
    return rails::unused(io, 3) && t733_radio_owned();
}

// The first triplet is available to mode 6. Mode 7 continues with the
// ASD LDO and the IPA SMPS. Never address a shared WLAN rail for write.
// Zero withdraws an AP vote, it is never a PMIC VSET.
enum class Direction { Observe, Prime, Raise, Drop, Verify };
constexpr unsigned fields[] = {0, 6, 1, 4, 7, 5, 2, 3};
constexpr unsigned requested[] = {1800, 7, 1, 2800, 7, 1, 2200, 1};
constexpr unsigned fieldCount = sizeof(fields) / sizeof(fields[0]);
static_assert(fieldCount == 8 && sizeof(fields) == sizeof(requested));
constexpr bool allowed(unsigned index, unsigned data, bool dropping)
{
    for (unsigned i = 0; i < fieldCount; ++i)
        if (index == fields[i]) return data == (dropping ? 0u : requested[i]);
    return false;
}
static_assert(target[0] == 0x42200 && target[1] == 0x42204 && target[6] == 0x42208 &&
              target[4] == 0x41400 && target[7] == 0x41408 && target[5] == 0x41404 &&
              target[2] == 0x42700 && target[3] == 0x42704);

template<class IO> int transfer(IO &io, unsigned index, bool reference, unsigned &previous,
                               Direction direction, unsigned payload, bool cleanup, bool &sent)
{
    using namespace equal;
    sent = false;
    const bool writing = direction == Direction::Raise || direction == Direction::Drop;
    const unsigned command = writing ? pen::writeMessage : message;
    if (index >= count || !idle(io) ||
        (!cleanup && (t733_radio_requested() || get_system_inshutdown()))) return -16;
    if (writing && (reference || cleanup != (direction == Direction::Drop) ||
        !allowed(index, payload, cleanup) || !t733_bt_reset_low(cleanup ? 3 : 2))) return -22;
    if ((!writing && payload) || (direction == Direction::Prime && !reference)) return -22;
    // Keep the post-write observation in its own slot, independent of
    // the data or acknowledgement left behind by a write in position 3.
    const unsigned pos = direction == Direction::Observe ? position(index) + 3 :
                         direction == Direction::Verify ? 4 : 3;
    const unsigned bit = 1u << pos;
    const unsigned msg = field(pos, 0), addr = field(pos, 1), data = field(pos, 2);
    const unsigned state = field(pos, 3), reply = field(pos, 4);
    const unsigned a = reference ? (index < 6 ? address[2] : pen::gateAddress) : target[index];
    const unsigned expected = index < 6 ? value[2] : penWord;
    static_assert(address[2] == 0x300b0 && value[2] == 3);
    // The earlier write can leave its completion and a zero response.
    const unsigned old = io.read(state);
    if (io.read(msg) || io.read(addr) || io.read(data) || io.read(reply) != previous ||
        (!reference && previous != expected) ||
        (old && old != 0x10101)) return -17;
    auto clear = [&](bool issued) {
        const unsigned c = io.read(ctrl), e = io.read(enable), w = io.read(wait);
        const unsigned m = io.read(msg), t = io.read(addr), d = io.read(data);
        if (io.read(status) != 1 || (d && d != payload) || (e && e != bit) ||
            (w && w != bit) || (m && m != command) || (t && t != a)) return false;
        if (issued) {
            if (c != trigger || e != bit || w != bit || m != command || t != a || d != payload ||
                (io.read(state) & 0x10100) != 0x10100 || !put(io, ctrl, mode)) return false;
        } else if (c && c != mode) return false;
        if ((c && !put(io, ctrl, 0)) || (e && !put(io, enable, 0)) || (w && !put(io, wait, 0)))
            return false;
        if (issued && (io.read(irq) & 2)) io.write(ack, 2);
        if ((m && !put(io, msg, 0)) || (t && !put(io, addr, 0)) || (d && !put(io, data, 0))) return false;
        return idle(io) && !io.read(msg) && !io.read(addr) && !io.read(data);
    };
    if (!put(io, ctrl, mode) || !put(io, msg, command) || !put(io, addr, a) ||
        (payload && !put(io, data, payload)) ||
        !put(io, wait, bit) || !put(io, enable, bit) || !peer(io) ||
        io.read(status) != 1 || io.read(irq) || io.read(ctrl) != mode ||
        io.read(enable) != bit || io.read(wait) != bit || io.read(msg) != command ||
        io.read(addr) != a || io.read(data) != payload || io.read(state) != old || io.read(reply) != previous ||
        (writing && !t733_bt_reset_low(cleanup ? 3 : 2)) || !t733_radio_owned() ||
        (!cleanup && (t733_radio_requested() || get_system_inshutdown())))
        return clear(false) ? -22 : -5;
    sent = true;
    io.write(ctrl, trigger);
    // A completed bit alone could be left over from WLAN. A write can
    // leave its reply unchanged. In that case require an observed busy
    // edge, command-status transition or fresh TCS1 interrupt. A read
    // must still have a changed value. Never infer a vote from an ACK.
    bool changed = false;
    unsigned seen = 0;
    for (unsigned n = 0; n <= 500; ++n) {
        seen |= io.read(irq);
        const unsigned s = io.read(state), idleNow = io.read(status);
        if (!idleNow || s != old) changed = true;
        if ((s & 0x10100) == 0x10100 && idleNow == 1) {
            const unsigned word = io.read(reply);
            if (word != previous || ((changed || (seen & 2)) && n >= 10)) {
                const bool valid = s == 0x10101 && !(seen & ~2u) && n < 100 &&
                    io.read(reply) == word && io.read(state) == s;
                if (!clear(true)) return -5;
                if (!writing && word == previous) return -35;
                previous = word;
                if (!valid) return -11;
                if (reference && word != expected) return -34;
                return 0;
            }
        }
        if (n != 500) io.pause();
    }
    // Do not clear a possibly live transaction or repurpose its slot.
    return -60;
}

template<class IO> int readOne(IO &io, unsigned index, bool reference, unsigned &previous,
                              bool cleanup = false, Direction direction = Direction::Observe)
{
    bool sent;
    return transfer(io, index, reference, previous, direction, 0, cleanup, sent);
}

template<class IO> bool observe(IO &io, const pen::Rail &rail)
{
    unsigned votes[count] {}, previous[3] {}, flags = 0, other = 0;
    auto record = [&](unsigned i, unsigned word) {
        const unsigned offset = target[i] & 15;
        const unsigned mask = offset == 0 ? 0x1fffu : offset == 4 ? 1u : 7u;
        votes[i] = word & mask;
        flags |= (word >> 31) << i;
        if (word & ~(mask | 0x80000000u)) other |= 1u << i;
    };
    for (unsigned i = 0; i < 6; ++i) {
        auto &word = previous[position(i)];
        int rc = readOne(io, i, true, word);
        const bool ref = !rc;
        if (ref) rc = readOne(io, i, false, word);
        if (rc) {
            printf("T733 BTVR: rc=%d completed=%u idle=%u ref=%u\n", rc, i, unsigned(idle(io)), unsigned(ref));
            return false;
        }
        record(i, word);
    }
    printf("T733 BTVR: rc=0 io=%u/%u ipa=%u/%u asd=%u/%u\n",
        votes[0], votes[1], votes[2], votes[3], votes[4], votes[5]);
    // A reference from the same VRM address class distinguishes a zero
    // from a stale reply, including when the requested mode equals XO=3.
    // Only the caller can release this rail, and its slots remain untouched.
    const bool penOn = !rail.blocked && !rail.finished && rail.enabled && rail.changed &&
                       rail.words[pen::Voltage] == 3300 && rail.words[pen::Enable] == 1 &&
                       rail.words[pen::Mode] == 7 && rail.issued == rail.cleaned &&
                       rail.completed == rail.cleaned;
    unsigned done = 0, refs = 0;
    int rc = !penOn ? -6 : other ? -33 : 0;
    for (unsigned i = 6; !rc && i < count; ++i) {
        auto &word = previous[position(i)];
        rc = readOne(io, i, true, word);
        if (rc) break;
        ++refs;
        rc = readOne(io, i, false, word);
        if (rc) break;
        record(i, word);
        ++done;
        if (other) rc = -33;
    }
    printf("T733 BTREQ: rc=%d done=%u refs=%u idle=%u flags=%x other=%x\n",
           rc, done, refs, unsigned(idle(io)), flags, other);
    if (!rc)
        printf("T733 BTREQ: mode=%u/%u/%u b1=%u/%u b7=%u/%u b8=%u/%u\n",
               votes[6], votes[7], votes[8], votes[9], votes[12], votes[10], votes[13], votes[11], votes[14]);
    if (rc || flags || other || !idle(io)) return false;
    for (auto fieldValue : votes) if (fieldValue) return false;
    return true;
}
} // namespace supply
} // namespace t733::bluetooth

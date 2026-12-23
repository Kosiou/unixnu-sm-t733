// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included by the sole DRV2 owner after EqualVote, RailCycle and PenSupply.
// Only completed guard positions 6 (read) and 7 (write). Reserve 0..2
// for restoration, 3..5 for Bluetooth and 9..15 for the digitizer.
#pragma once

namespace t733::sensors::lpi {
constexpr unsigned slot = 6, writeSlot = 7, reference = 0x80000000u | 3300;
constexpr unsigned cx = 0x30030, mx = 0x30040, xo = 0x300b0;
constexpr unsigned targets[] = {pen::gateAddress, cx, pen::gateAddress, mx};
static_assert(pen::readMessage == 0x108 && pen::writeMessage == 0x10108 &&
              pen::gateAddress == 0x41500 && writeSlot < pen::first &&
              equal::address[2] == xo && equal::value[2] == 3);

inline bool active(const pen::Rail &rail)
{
    return t733_radio_owned() && !t733_radio_requested() && !get_system_inshutdown() &&
           !t733_pen_quiet() && !rail.blocked && !rail.finished && rail.enabled && rail.changed &&
           rail.words[pen::Voltage] == 3300 && rail.words[pen::Enable] == 1 &&
           rail.words[pen::Mode] == 7 && rail.issued == rail.cleaned && rail.completed == rail.cleaned;
}

template<class IO> bool idle(IO &io)
{
    return t733_radio_owned() && rails::unused(io, 3) &&
           !io.read(equal::field(slot, 0)) && !io.read(equal::field(slot, 1)) &&
           !io.read(equal::field(slot, 2));
}

struct Sample {
    unsigned sent = 0, done = 0, clean = 0, last = 0;
    unsigned initial = 0, prior = 0;
    unsigned seen = 0, tagged = 0, other = 0, values[4] = {};
    bool released = true;
};

enum class Action { Read, Raise, Drop };

template<unsigned pos, class IO>
int transfer(IO &io, const pen::Rail &rail, Sample &r, unsigned target, Action op, bool cleanup)
{
    using namespace equal;
    static_assert(pos == slot || pos == writeSlot);
    constexpr unsigned msg = field(pos, 0), addr = field(pos, 1), data = field(pos, 2);
    constexpr unsigned state = field(pos, 3), reply = field(pos, 4), bit = 1u << pos;
    const bool writing = op != Action::Read, lpi = target == cx || target == mx;
    if (writing && (pos != writeSlot || !lpi || cleanup != (op == Action::Drop))) return -22;
    if (!lpi && target != pen::gateAddress && target != xo) return -22;
    const unsigned command = writing ? pen::writeMessage : pen::readMessage;
    const unsigned payload = op == Action::Raise ? 6u : 0u;
    if ((!cleanup && !active(rail)) || !idle(io) || !r.released ||
        io.read(msg) || io.read(addr) || io.read(data) ||
        r.sent != r.done || r.sent != r.clean) return -16;
    // A different position has completed since the guard. Its status
    // may have cleared. Never use the old reply as a measurement.
    const unsigned old = io.read(state), before = io.read(reply);
    if (!r.sent) {
        r.initial = !old ? 1 : old == 0x10101 ? 2 : 3;
        r.prior = !before ? 0 : before == reference ? 2 : 1;
        r.last = before;
    }
    if ((old && old != 0x10101) || before != r.last || io.read(reply) != before ||
        io.read(state) != old || !idle(io) || (lpi && before != reference) ||
        (target == pen::gateAddress && before == reference) ||
        (target == xo && before == 3)) return -17;
    auto clear = [&](bool issued) {
        const unsigned c = io.read(ctrl), e = io.read(enable), w = io.read(wait);
        const unsigned m = io.read(msg), a = io.read(addr);
        const unsigned d = io.read(data);
        if (!t733_radio_owned() || io.read(status) != 1 || (d && d != payload) ||
            (e && e != bit) || (w && w != bit) || (m && m != command) || (a && a != target))
            return false;
        if (issued) {
            if (c != trigger || e != bit || w != bit || m != command || a != target || d != payload ||
                (io.read(state) & 0x10100) != 0x10100 || !put(io, ctrl, mode)) return false;
        } else if (c && c != mode) return false;
        if ((c && !put(io, ctrl, 0)) || (e && !put(io, enable, 0)) ||
            (w && !put(io, wait, 0))) return false;
        if (issued && (io.read(irq) & 2)) io.write(ack, 2);
        if ((m && !put(io, msg, 0)) || (a && !put(io, addr, 0)) ||
            (d && !put(io, data, 0))) return false;
        r.released = idle(io) && !io.read(msg) && !io.read(addr) && !io.read(data);
        if (issued && r.released) ++r.clean;
        return r.released;
    };
    r.released = false;
    if (!put(io, ctrl, mode) || !put(io, msg, command) || !put(io, addr, target) ||
        (payload && !put(io, data, payload)) ||
        !put(io, wait, bit) || !put(io, enable, bit) || !peer(io) || io.read(status) != 1 ||
        io.read(irq) || io.read(ctrl) != mode || io.read(enable) != bit || io.read(wait) != bit ||
        io.read(msg) != command || io.read(addr) != target || io.read(data) != payload ||
        io.read(state) != old || io.read(reply) != r.last || !t733_radio_owned() ||
        (!cleanup && !active(rail)))
        return clear(false) ? -22 : -5;
    ++r.sent;
    io.write(ctrl, trigger);
    unsigned irqs = 0;
    bool edge = false;
    for (unsigned n = 0; n <= 500; ++n) {
        irqs |= io.read(irq);
        const unsigned s = io.read(state), ready = io.read(status);
        if (!ready || s != old) edge = true;
        if ((s & 0x10100) == 0x10100 && ready == 1) {
            const unsigned word = io.read(reply);
            if (word != r.last || ((edge || (irqs & 2)) && n >= 10)) {
                ++r.done;
                const bool valid = s == 0x10101 && !(irqs & ~2u) && n < 100 &&
                                   io.read(reply) == word && io.read(state) == s;
                if (!clear(true)) return -5;
                if (!writing && word == r.last) return -35;
                r.last = word;
                if (!valid) return -11;
                if (target == pen::gateAddress && word != reference) return -34;
                if (target == xo && word != 3) return -37;
                return 0;
            }
        }
        if (n != 500) io.pause();
    }
    // A deadline never proves command completion. Do not clear an in-flight read.
    return -60;
}

template<class IO> int readNext(IO &io, const pen::Rail &rail, Sample &r)
{
    const unsigned index = r.sent;
    if (index >= 8 || (index && !(index & 1) && r.last > 6)) return -16;
    int rc = transfer<slot>(io, rail, r, targets[index & 3], Action::Read, false);
    if (rc || !(index & 1)) return rc;
    const unsigned k = index >> 1;
    r.seen |= 1u << k;
    r.values[k] = r.last & 15;
    r.tagged |= (r.last >> 31) << k;
    if (r.last & ~0x8000000fu) r.other |= 1u << k;
    if (r.last > 6) return -33;
    return k >= 2 && r.values[k - 2] != r.last ? -36 : 0;
}

// Return ownership independently of the observation. An unexpected
// selector cannot authorize a power vote or strand a cleanly released bank.
template<class IO> bool observe(IO &io, const pen::Rail &rail, bool &baseline)
{
    Sample s {};
    int rc = 0;
    while (!rc && s.sent < 8) rc = readNext(io, rail, s);
    const bool safe = s.released && s.sent == s.clean && idle(io);
    if (!safe && !rc) rc = -5;
    baseline = !rc && safe && s.sent == 8 && s.seen == 15 && !s.tagged && !s.other &&
               !s.values[0] && !s.values[1] && !s.values[2] && !s.values[3];
    printf("T733 ADSP slot initial=%u prior=%u\n", s.initial, s.prior);
    printf("T733 ADSP lpi rc=%d sent=%u done=%u clean=%u idle=%u seen=%x tagged=%x other=%x cx=%u/%u mx=%u/%u\n",
           rc, s.sent, s.done, s.clean, unsigned(safe), s.seen, s.tagged, s.other,
           s.values[0], s.values[2], s.values[1], s.values[3]);
    return safe;
}
} // namespace t733::sensors::lpi

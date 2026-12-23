// SPDX-License-Identifier: BSD-2-Clause-Patent
// Private SM-T733 board. Included after the active TCS definitions in Pas.cpp.
// Only the radio owner uses this bank, including after the input worker stops.
#pragma once
#include <stdint.h>

extern "C" bool t733_pen_waiting(void);
extern "C" bool t733_pen_claim_bus(void);
extern "C" bool t733_pen_safe_to_enable(void);
extern "C" bool t733_pen_supply_observed(bool usable);
extern "C" bool t733_pen_quiet(void);
extern "C" bool t733_pen_handoff_ok(void);
extern "C" bool t733_pen_release_pins(void);
extern "C" void t733_pen_request_stop(void);
extern "C" void t733_pen_stop(void);

namespace t733::pen {
struct Binding {
    unsigned address = 0, matches = 0, aliases = 0, groups = 0, vrm = 0;
    unsigned errors = 0;

    // Do not turn a prefix, a different slave, or a conflicting duplicate
    // into a command. Repeated identical names occur on this board.
    bool resolve(const volatile uint8_t *p, unsigned size)
    {
        *this = {};
        if (!p || size != 0x20000) {
            return false;
        }
        auto half = [p](unsigned n) { return unsigned(p[n]) | (unsigned(p[n + 1]) << 8); };
        auto word = [&](unsigned n) { return half(n) | (half(n + 2) << 16); };
        if (word(4) != 0x0c0330db) {
            return false;
        }
        for (unsigned pass = 0; pass < 2; ++pass) {
            for (unsigned h = 8; h < 136 && half(h); h += 16) {
                const unsigned slave = half(h), first = 144 + half(h + 2), count = half(h + 6);
                if (first > size || count > (size - first) / 24) {
                    return false;
                }
                if (!pass) {
                    ++groups;
                    if (slave == 4) {
                        vrm += count;
                    }
                }
                for (unsigned i = 0; i < count; ++i) {
                    const unsigned entry = first + i * 24, resource = word(entry + 16);
                    // "ldoc13" padded out to the full eight-byte identifier.
                    const bool target = word(entry) == 0x636f646c && word(entry + 4) == 0x3331;
                    if (pass) {
                        if (!target && address && (resource & ~15u) == (address & ~15u)) {
                            ++aliases;
                        }
                    } else if (target) {
                        if (!matches) {
                            address = resource;
                        }
                        ++matches;
                        if (slave != 4 || (resource >> 16) != 4 || (resource & 15u) ||
                            resource != address) {
                            ++errors;
                        }
                    }
                }
            }
        }
        return groups == 4 && vrm == 66 && matches && !errors && !aliases;
    }
};

constexpr unsigned gateAddress = 0x41500; // WPSS47, T733XXS9DYF1 only
constexpr unsigned first = 9, slots = 7;
constexpr unsigned readMessage = 8u | (1u << 8), writeMessage = readMessage | (1u << 16);
// Linux qcom-rpmh-regulator reads a status-tagged response word. For
// PMIC5 LDO VRM settings only these field bits carry the requested value.
constexpr unsigned voltageMask = 0x1fffu, enableMask = 1u, modeMask = 7u;
static_assert(first + slots == 16 && readMessage == 0x108 && writeMessage == 0x10108);

template<class IO> bool idle(IO &io)
{
    return equal::peer(io) && io.read(equal::status) == 1 && !io.read(equal::irq) &&
        !io.read(equal::enable) && !io.read(equal::wait) && !io.read(equal::ctrl);
}

// The register, direction, data and TCS position are fixed at compile time.
// The three reads can be repeated after a vote. Each *write* must use a
// fresh completion word, including the two positions kept for shutdown.
enum Op : unsigned { Voltage, Enable, Mode, Select, PowerOn, PowerOff, Restore };
struct Command {
    unsigned offset, data;
};
constexpr Command opcodes[slots] = {
    {0, 0}, {4, 0}, {8, 0}, {0, 3300}, {4, 1}, {4, 0}, {0, 3000}
};
static_assert(opcodes[PowerOff].data == 0 && opcodes[Restore].data == 3000);

struct Rail {
    unsigned words[3] = {}, prior[3] = {};
    unsigned issued = 0, completed = 0, cleaned = 0, touched = 0;
    bool changed = false, enabled = false, blocked = false, finished = true;

    // Keep readback distinct from the preceding reply in that position.
    // Expected replies on 9: 3000 -> 1. On 10: 0 -> 3000. On 11:
    // 7 -> 3300 -> 0. A rollback still has an independent reading if
    // the attempted change was acknowledged but did not take effect.
    unsigned location(Op op) const
    {
        if (op == Voltage && changed) {
            return (touched & (1u << (first + Restore))) ? Enable : Mode;
        }
        if (op == Enable && enabled) {
            return (touched & (1u << (first + PowerOff))) ? Mode : Voltage;
        }
        return op;
    }

    template<class IO> bool transact(IO &io, Op op)
    {
        using namespace equal;
        if (blocked || unsigned(op) >= slots || !t733_radio_owned() || !idle(io)) {
            return false;
        }
        const unsigned index = location(op), pos = first + index, bit = 1u << pos;
        const unsigned msg = field(pos, 0), addr = field(pos, 1), data = field(pos, 2);
        const unsigned state = field(pos, 3), reply = field(pos, 4);
        const bool writing = op >= Select, repeat = (touched & bit) != 0;
        const unsigned message = writing ? writeMessage : readMessage;
        const unsigned target = gateAddress + opcodes[op].offset, value = opcodes[op].data;
        const unsigned previous = writing ? 0u : prior[index];
        const unsigned priorState = io.read(state), priorReply = io.read(reply);
        if (io.read(msg) || io.read(addr) || io.read(data) ||
            (!repeat && (priorState || priorReply)) ||
            (repeat && (writing || (priorState && priorState != 0x10101) ||
                        (priorReply && priorReply != previous)))) {
            return false;
        }
        auto clearOwned = [&](bool sent) {
            const unsigned c = io.read(ctrl), e = io.read(enable), w = io.read(wait);
            const unsigned m = io.read(msg), a = io.read(addr), d = io.read(data);
            if (io.read(status) != 1 || (d && d != value) || (e && e != bit) ||
                (w && w != bit) || (a && a != target) || (m && m != message)) {
                return false;
            }
            if (sent) {
                if (c != trigger || e != bit || w != bit || m != message || a != target ||
                    d != value || (io.read(state) & 0x10100) != 0x10100 || !put(io, ctrl, mode)) {
                    return false;
                }
            } else if (c && c != mode) {
                return false;
            }
            if ((c && !put(io, ctrl, 0)) || (e && !put(io, enable, 0)) || (w && !put(io, wait, 0))) {
                return false;
            }
            if (sent && (io.read(irq) & 2)) {
                io.write(ack, 2);
            }
            if ((m && !put(io, msg, 0)) || (a && !put(io, addr, 0)) || (d && !put(io, data, 0))) {
                return false;
            }
            return idle(io) && !io.read(msg) && !io.read(addr) && !io.read(data);
        };
        if (!put(io, ctrl, mode) || !put(io, msg, message) || !put(io, addr, target) ||
            (writing && !put(io, data, value)) || !put(io, wait, bit) || !put(io, enable, bit) ||
            !peer(io) || io.read(status) != 1 || io.read(irq) || io.read(ctrl) != mode ||
            io.read(enable) != bit || io.read(wait) != bit || io.read(msg) != message ||
            io.read(addr) != target || io.read(data) != value ||
            (!repeat && (io.read(state) || io.read(reply))) ||
            ((op == Select || op == PowerOn) && (t733_radio_requested() ||
                !t733_wlan_runtime_open() || !t733_pen_safe_to_enable()))) {
            blocked = !clearOwned(false);
            return false;
        }
        if (op == Select) {
            changed = true;
        } else if (op == PowerOn) {
            enabled = true;
        }
        ++issued;
        touched |= bit;
        io.write(ctrl, trigger);
        // A read slot can still hold its last completed status. Allow
        // turnaround before polling and require a transition in its data.
        if (repeat) {
            io.pause();
        }
        unsigned interrupts = 0;
        for (unsigned poll = 0; poll <= 500; ++poll) {
            interrupts |= io.read(irq);
            const unsigned last = io.read(state);
            if ((last & 0x10100) == 0x10100 && io.read(status) == 1) {
                const unsigned result = io.read(reply);
                if (repeat && result == previous && poll < 10) {
                    io.pause();
                    continue;
                }
                ++completed;
                const bool stable = io.read(reply) == result && io.read(state) == last;
                if (!clearOwned(true)) {
                    blocked = true;
                    return false;
                }
                ++cleaned;
                const bool fresh = !repeat || result != previous;
                if (!writing) {
                    prior[index] = result;
                    words[op] = op == Voltage ? result & voltageMask :
                        op == Enable ? result & enableMask : result & modeMask;
                }
                const bool valid = stable && fresh && last == 0x10101 && !(interrupts & ~2u) && poll < 100;
                printf("T733 pen: vote op=%u slot=%u answer=%x status=%x irq=%x polls=%u valid=%u\n",
                    unsigned(op), pos, result, last, interrupts, poll, unsigned(valid));
                return valid;
            }
            if (poll != 500) {
                io.pause();
            }
        }
        // No second writer or reuse when a request may still be pending.
        printf("T733 pen: supply timeout op=%u slot=%u\n", unsigned(op), pos);
        blocked = true;
        return false;
    }

    bool finishRelease()
    {
        if (!finished || blocked || changed || enabled || issued != cleaned ||
            completed != cleaned || !t733_pen_handoff_ok()) {
            return false;
        }
        if (!t733_pen_release_pins()) {
            blocked = true;
            return false;
        }
        return true;
    }

    // All rollback commands use the same AP active set as the acquisition.
    // Even a late completion may have changed a request. Never lower a
    // selected voltage until disable has completed and read back as zero.
    template<class IO> bool release(IO &io)
    {
        if (finished) {
            return finishRelease();
        }
        if (!t733_pen_quiet()) {
            t733_pen_stop();
        }
        if (!t733_pen_quiet()) {
            return false;
        }
        finished = true;
        // A different controller may have taken the pads. Do not power it
        // down, reuse the TCS slots, or report a successful orderly return.
        if (!t733_pen_handoff_ok()) {
            blocked = true;
        }
        if (enabled && transact(io, PowerOff) && transact(io, Enable) && words[Enable] == 0) {
            enabled = false;
        }
        if (!enabled && changed && transact(io, Restore) &&
            transact(io, Voltage) && words[Voltage] == 3000) {
            changed = false;
        }
        const bool safe = finishRelease();
        printf("T733 pen: rail release sent=%u completed=%u clear=%u changed=%u enabled=%u blocked=%u safe=%u\n",
            issued, completed, cleaned, unsigned(changed), unsigned(enabled), unsigned(blocked), unsigned(safe));
        return safe;
    }

    template<class IO> bool acquire(const volatile uint8_t *db, IO &io)
    {
        if (!t733_pen_waiting()) {
            finished = true;
            return true;
        }
        Binding a{}, b{};
        const bool found = a.resolve(db, 0x20000);
        io.barrier();
        const bool same = b.resolve(db, 0x20000) && found && a.address == gateAddress &&
            b.address == a.address && a.matches == 1 && b.matches == 1;
        printf("T733 pen: ldoc13 groups=%u vrm=%u matches=%u addr=%x aliases=%u errors=%u stable=%u\n",
            a.groups, a.vrm, a.matches, a.address, a.aliases, a.errors, unsigned(same));
        bool fresh = same && idle(io);
        for (unsigned i = 0; i < 16 && fresh; ++i) {
            for (unsigned j = 0; j < 5; ++j) {
                if (io.read(equal::field(i, j))) {
                    fresh = false;
                    break;
                }
            }
        }
        if (!fresh || !t733_pen_claim_bus()) {
            printf("T733 pen: rail unavailable fresh=%u\n", unsigned(fresh));
            finished = true;
            return finishRelease();
        }
        finished = false;
        const bool observed = transact(io, Voltage) && transact(io, Enable) && transact(io, Mode);
        const bool known = observed && words[Voltage] == 3000 && words[Enable] == 0 && words[Mode] == 7;
        printf("T733 pen: supply raw=%x/%x/%x known=%u\n",
            words[Voltage], words[Enable], words[Mode], unsigned(known));
        const bool powered = known && transact(io, Select) && transact(io, Voltage) &&
            words[Voltage] == 3300 && transact(io, PowerOn) && transact(io, Enable) &&
            words[Enable] == 1 && !t733_radio_requested() && t733_wlan_runtime_open();
        printf("T733 pen: rail active=%u mv=%u en=%u mode=%u\n",
            unsigned(powered), words[Voltage], words[Enable], words[Mode]);
        if (!t733_pen_supply_observed(powered)) {
            return release(io);
        }
        return true;
    }
};
} // namespace t733::pen

// SPDX-License-Identifier: BSD-2-Clause-Patent
// SM-T733 active set. No sleep or wake sets, voltage programming, clock
// changes or ownership of WLAN's PAS session.
#pragma once
#include "AdspRails.h"

namespace t733::sensors::lpi {
struct Mailbox {
    volatile uint32_t *memory = nullptr, *send = nullptr;
    unsigned size = 0, off = 0, issued = 0, consumed = 0, slow = 0;

    static void sync() { __asm__ volatile("dsb sy" ::: "memory"); }

    bool idle() const
    {
        return image::mailboxIdle(memory) && size == memory[13] && off == memory[14] &&
               !memory[off / 4];
    }

    bool bind(volatile uint32_t *m, volatile uint32_t *doorbell)
    {
        if (memory || !m || !doorbell || (uintptr_t(m) & 4095) ||
            (uintptr_t(doorbell) & 4095) != 12 || !image::mailboxIdle(m)) return false;
        size = m[13];
        off = m[14];
        if (off < 64 || off % 4 || off > 1024 || size < 100 || size > 1024 - off) return false;
        memory = m;
        send = doorbell;
        sync();
        return idle();
    }

    int notify(bool on)
    {
        constexpr unsigned length = 96;
        static constexpr char start[length] = "{class: image, res: load_state, name: adsp, val: on}";
        static constexpr char stop[length] = "{class: image, res: load_state, name: adsp, val: off}";
        auto allowed = [&] {
            return t733_radio_owned() && (!on || (!t733_radio_requested() && !get_system_inshutdown()));
        };
        if (!allowed() || !send || issued != consumed || issued != (on ? 0u : 1u) || !idle()) return -16;
        const char *s = on ? start : stop;
        auto word = [s](unsigned i) {
            uint32_t v = 0;
            for (unsigned k = 0; k < 4; ++k)
                v |= uint32_t(uint8_t(s[4*i+k])) << (8*k);
            return v;
        };
        volatile uint32_t *packet = memory + off / 4;
        for (unsigned i = 0; i < length / 4; ++i) packet[i+1] = word(i);
        sync();
        for (unsigned i = 0; i < length / 4; ++i)
            if (packet[i+1] != word(i)) return -5;
        if (!allowed() || !idle()) return -16;
        sync();
        packet[0] = length;
        sync();
        ++issued;
        *send = 0; // QMP AOP client and signal
        sync();
        for (unsigned n = 0; n <= 1500; ++n) {
            const unsigned remaining = packet[0];
            sync();
            if (!remaining && idle()) {
                ++consumed;
                if (n < 500) return 0;
                slow |= on ? 1 : 2;
                return -11;
            }
            if (remaining && remaining != length) return -5;
            if (n != 1500) IOSleep(1);
        }
        // Do not overwrite an outstanding message, even to report off.
        return -60;
    }
};

struct Proxy {
    Mailbox aop {};
    Sample read {}, write {};
    unsigned touched = 0, raised = 0, lowered = 0, dropped = 0;
    unsigned checks = 0, tagged = 0, invalid = 0, clock = 0;
    unsigned seen[4] {}, step = 0;
    int rc = 0, undo = 0;
    bool safe = true, exercised = false;

    template<class IO> bool available(IO &io) const
    {
        return read.released && write.released && read.sent == read.clean &&
               write.sent == write.clean && lpi::idle(io) &&
               !io.read(equal::field(writeSlot, 0)) && !io.read(equal::field(writeSlot, 1)) &&
               !io.read(equal::field(writeSlot, 2));
    }

    template<unsigned pos, class IO>
    int prime(IO &io, const pen::Rail &rail, Sample &sample, bool cleanup)
    {
        // A shutdown can arrive immediately after a reference read. In that
        // case, alternate the two known references before reading it again.
        if ((sample.sent ? sample.last : io.read(equal::field(pos, 4))) == reference) {
            const int err = transfer<pos>(io, rail, sample, xo, Action::Read, cleanup);
            if (err) return err;
        }
        return transfer<pos>(io, rail, sample, pen::gateAddress, Action::Read, cleanup);
    }

    template<class IO> int clockCheck(IO &io, const pen::Rail &rail, unsigned index, bool cleanup)
    {
        int err = prime<slot>(io, rail, read, cleanup);
        if (!err) err = transfer<slot>(io, rail, read, xo, Action::Read, cleanup);
        if (!err) clock |= 1u << index;
        return err;
    }

    template<class IO> int vote(IO &io, const pen::Rail &rail, unsigned i, bool release)
    {
        if (i >= 2 || !available(io)) return -16;
        const unsigned mask = 1u << i, addr = i ? mx : cx;
        if (release ? (!(touched & mask) || (lowered & mask)) :
            (touched != mask - 1 || raised != touched || !active(rail))) return -22;
        int err = prime<writeSlot>(io, rail, write, release);
        if (err) return err;
        const unsigned before = write.sent;
        const int issued = transfer<writeSlot>(io, rail, write, addr,
                                               release ? Action::Drop : Action::Raise, release);
        if (write.sent == before) return issued ? issued : -5;
        (release ? lowered : touched) |= mask;
        // A completed but late vote still needs a readback and a withdrawal.
        if (!available(io) || (issued && issued != -11)) return issued ? issued : -5;
        err = prime<slot>(io, rail, read, true);
        if (!err) err = transfer<slot>(io, rail, read, addr, Action::Read, true);
        if (err) return err;
        const unsigned n = i + (release ? 2u : 0u);
        checks |= 1u << n;
        seen[n] = read.last & 15;
        if (read.last >> 31) tagged |= 1u << n;
        if (read.last & ~0x8000000fu) invalid |= 1u << n;
        if ((read.last & 0x7fffffffu) != (release ? 0u : 6u)) return -84;
        (release ? dropped : raised) |= mask;
        return issued;
    }

    template<class IO> int acquire(IO &io, const pen::Rail &rail)
    {
        step = 1;
        if (!active(rail) || !available(io) || !aop.idle()) return -16;
        int err = clockCheck(io, rail, 0, false);
        if (err) return err;
        step = 2;
        err = aop.notify(true);
        if (err) return err;
        for (unsigned i = 0; i < 2; ++i) {
            step = 3 + i;
            err = vote(io, rail, i, false);
            if (err) return err;
        }
        step = 5;
        err = clockCheck(io, rail, 1, false);
        if (err) return err;
        return raised == 3 && available(io) && active(rail) && aop.idle() ? 0 : -16;
    }

    template<class IO> bool finish(IO &io, const pen::Rail &rail)
    {
        const auto remember = [&](int result) { if (result && !undo) undo = result; };
        // The T733 proxy driver releases CX and then MX. WLAN continues
        // to own XO. Do not send load_state=off while any vote is pending.
        for (unsigned i = 0; i < 2 && available(io); ++i)
            if (touched & (1u << i)) remember(vote(io, rail, i, true));
        if (available(io) && touched == dropped && aop.issued == 1 && aop.consumed == 1) {
            remember(clockCheck(io, rail, 2, true));
            if (available(io)) remember(aop.notify(false));
        }
        safe = available(io) && lowered == touched && dropped == touched &&
               aop.issued == aop.consumed && (aop.issued == 0 || (aop.issued == 2 && aop.idle()));
        return safe;
    }

    void report() const
    {
        printf("T733 ADSP proxy rc=%d step=%u used=%u undo=%d safe=%u qmp=%u/%u slow=%x xo=%x sent=%u/%u clean=%u/%u\n",
               rc, step, unsigned(exercised), undo, unsigned(safe), aop.issued, aop.consumed, aop.slow,
               clock, read.sent, write.sent, read.clean, write.clean);
        printf("T733 ADSP vote up=%x held=%x down=%x restored=%x checks=%x tagged=%x other=%x cx=%u/%u mx=%u/%u\n",
               touched, raised, lowered, dropped, checks, tagged, invalid, seen[0], seen[2], seen[1], seen[3]);
    }
};
} // namespace t733::sensors::lpi

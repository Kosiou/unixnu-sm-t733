// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included by the SE7 clock owner. Program only the idle controller.
// Optional mode 5 uses the internal FIFO path only after configuration.
#include "T733BtLink.h"

namespace {
namespace se7 {
constexpr uint32_t cmd = 0x17860, cfg = cmd + 4, master = 0x48, slave = 0x4c;
constexpr uint32_t dividerMask = 0xfff1, formatRate = 115200, samples = 16;
constexpr uint32_t parentHz = 300000000, numerator = 384, denominator = 15625;
constexpr uint32_t sourceHz = parentHz / denominator * numerator;
constexpr uint32_t divider = sourceHz / (samples * formatRate);
constexpr uint32_t run = (divider << 4) | 1;
static_assert(parentHz % denominator == 0 && sourceHz == 7372800 && divider == 4 &&
              sourceHz == formatRate * samples * divider);

struct Parent {
    uint32_t voted, locked, l, alpha, post;

    void get()
    {
        // The A6xx driver holds the fixed GPLL0. Never change its vote.
        voted = read32(board.gcc, 0x52010) & 1;
        locked = read32(board.gcc, 0) >> 31;
        l = read32(board.gcc, 4) & 0xffff;
        alpha = read32(board.gcc, 0x40) & 0xffff;
        post = (read32(board.gcc, 0x0c) >> 8) & 15;
    }

    bool valid() const
    {
        // 19.2 MHz * (31 + 1/4), then divide by two.
        return voted && locked && l == 31 && alpha == 0x4000 && post == 1;
    }
};

struct Setting {
    uint32_t offset, mask, value;
};

// clk-rcg2.c, gcc-yupik.c. Source 6, HID 1, dual-edge mode.
constexpr Setting clockFields[] = {
    {cmd + 8, 0xffff, numerator},
    {cmd + 12, 0xffff, ~(denominator - numerator) & 0xffff},
    {cmd + 16, 0xffff, ~denominator & 0xffff},
    // Bit 20 controls hardware gating, separate from the rate fields.
    // Retain its inherited value in both configurations.
    {cfg, 0x371f, (2u << 12) | (6u << 8) | 1}
};

// Four little-endian octets per FIFO word, including the last-vector bit.
constexpr uint32_t vector(unsigned i)
{
    return (i * 8u << 5) | (7u << 1) | unsigned(i == 3);
}
constexpr uint32_t pack0 = vector(0) | (vector(1) << 10);
constexpr uint32_t pack1 = vector(2) | (vector(3) << 10);
constexpr Setting lineFields[] = {
    {0x260, 0xfffff, pack0}, {0x264, 0xfffff, pack1},
    {0x284, 0xfffff, pack0}, {0x288, 0xfffff, pack1},
    {0x268, 0x3ff, 8}, {0x28c, 0x3ff, 8},
    {0x2a4, 1, 0}, {0x2a8, 1, 0}, {0x294, 0xffffff, 10 * 16}
};

template <unsigned N> struct Settings {
    uint32_t saved[N];
    uint32_t written;

    bool matches(uintptr_t base, const Setting (&fields)[N], bool running) const
    {
        for (unsigned i = 0; i < N; ++i) {
            const auto &f = fields[i];
            const auto expected = running ? (saved[i] & ~f.mask) | f.value : saved[i];
            if (read32(base, f.offset) != expected) return false;
        }
        return true;
    }

    bool snapshot(uintptr_t base, const Setting (&fields)[N])
    {
        for (unsigned i = 0; i < N; ++i) saved[i] = read32(base, fields[i].offset);
        return matches(base, fields, false);
    }

    bool apply(uintptr_t base, const Setting (&fields)[N], bool running, bool reverse = false)
    {
        bool ok = true;
        for (unsigned pos = 0; pos < N; ++pos) {
            const unsigned i = reverse ? N - 1 - pos : pos;
            const auto &f = fields[i];
            uint32_t requested = (saved[i] & ~f.mask) | f.value;
            if (requested == saved[i] || (!running && !(written & (1u << i)))) continue;
            const auto old = read32(base, f.offset);
            const auto want = running ? requested : saved[i];
            if (!running && old == want) continue;
            if (old != (running ? saved[i] : requested)) {
                if (running) return false;
                ok = false;
                continue;
            }
            written |= 1u << i;
            write32(base, f.offset, want);
            if (read32(base, f.offset) != want) {
                if (running) return false;
                ok = false;
            }
        }
        return ok && matches(base, fields, running);
    }
};

bool waitUpdate()
{
    for (unsigned n = 0; n <= 500; ++n) {
        if (!(read32(board.gcc, cmd) & 1)) return true;
        if (n < 500) IODelay(1);
    }
    return false;
}

bool update()
{
    if (!waitUpdate()) return false;
    const auto control = read32(board.gcc, cmd);
    if (control & 0x80000003) return false;
    write32(board.gcc, cmd, control | 1u);
    return waitUpdate() && !(read32(board.gcc, cmd) & 0x800000f3);
}

bool quiet(uintptr_t se)
{
    return !(read32(se, 0x40) & 0x1001) && !(read32(se, 0x258) & 1) &&
           !(read32(se, 0x800) & 0xfffffff) && !(read32(se, 0x804) & 0x1ffffff) &&
           !read32(se, 0x610) && !read32(se, 0x640) &&
           (read32(se, 0xe18) & 15) == 0 && (read32(se, 0xe1c) & 15) == 15 &&
           read32(se, 0x614) == 0x33c0007e && read32(se, 0x644) == 0x03001e36;
}

bool staticFormat(uintptr_t se)
{
    // No loopback, hardware CTS/RFR, 1 stop, no status or parity insertion.
    return !(read32(se, 0x22c) & 3) && !(read32(se, 0x25c) & 3) &&
           !(read32(se, 0x26c) & 0xffffff) && !(read32(se, 0x280) & 12) &&
           !(read32(se, 0x2ac) & 0x80000003) && !(read32(se, 0x254) & 3) &&
           !(read32(se, 0x7c) & 7) && !(read32(se, 0x80c) & 63) &&
           !(read32(se, 0x810) & 63) && (read32(se, 0x814) & 63) == 30;
}

#include "T733BtFifo.inc"
#include "T733BtVersion.inc"
#include "T733BtCapabilities.inc"

struct Setup {
    Parent parent;
    Settings<4> root;
    Settings<9> line;
    uint32_t initialM, initialS, mclk, sclk, step, check;
    bool verified, idle, restored, pins;
    fifo::Transfer transfer;
    bool internal, external;
    int rc;

    bool pinsReady() const
    {
        return external ? t733_bt_signal(t733::bluetooth::Signal::Powered) :
                          t733_bt_se7_isolated();
    }

    static bool clock(uintptr_t se, unsigned offset, uint32_t value)
    {
        if (read32(se, offset) != value) write32(se, offset, value);
        return read32(se, offset) == value;
    }

    static bool active(uint32_t vote)
    {
        // Restoration must still be possible if shutdown has just started.
        return read32(board.gcc, se7VoteReg) == (vote | se7Vote) &&
               !(read32(board.gcc, 0x1785c) & 0x80000000) &&
               !(read32(board.gcc, cmd) & 0x80000000);
    }

    bool snapshot(uintptr_t se, uint32_t vote, const Se7State &state)
    {
        parent.get();
        const auto reject = [&](unsigned reason) { check = reason; return false; };
        if (!parent.valid()) return reject(1);
        if (!se7Clocked(vote)) return reject(2);
        if (!pinsReady()) return reject(3);
        if (!quiet(se)) return reject(4);
        if (!staticFormat(se)) return reject(5);
        if (state.info[7] != 0x11 || state.info[8]) return reject(6);
        if (state.uart[2] || state.uart[5] || state.uart[6] || state.uart[7] != 1 ||
            state.uart[8] != 1) return reject(7);
        if (!root.snapshot(board.gcc, clockFields)) return reject(8);
        if (!line.snapshot(se, lineFields)) return reject(9);
        for (unsigned i = 0; i < 4; ++i) {
            if (root.saved[i] & clockFields[i].mask) return reject(10 + i);
        }
        initialM = read32(se, master);
        initialS = read32(se, slave);
        if ((initialM & dividerMask) != 0x11 || (initialS & dividerMask)) return reject(14);
        if (touchStop.stopping()) return reject(15);
        if (!pinsReady()) return reject(16);
        if (!se7Clocked(vote)) return reject(17);
        if (!quiet(se)) return reject(18);
        return true;
    }

    int configure(uintptr_t se, uint32_t vote)
    {
        step = 1;
        if (!clock(se, master, initialM & ~1u) || read32(se, slave) != initialS ||
            !quiet(se) || !active(vote)) return -5;
        step = 2;
        if (!root.apply(board.gcc, clockFields, true)) return -5;
        if (!update()) return -60;
        if (!root.matches(board.gcc, clockFields, true) || !active(vote) ||
            !quiet(se) || touchStop.stopping()) return -11;
        step = 3;
        if (!line.apply(se, lineFields, true) || !staticFormat(se)) return -5;
        step = 4;
        const auto targetM = (initialM & ~dividerMask) | run;
        const auto targetS = (initialS & ~dividerMask) | run;
        if (!clock(se, master, targetM) || !clock(se, slave, targetS)) return -5;
        for (unsigned i = 0; i < 2; ++i) {
            IODelay(2);
            Parent current {};
            current.get();
            if (!current.valid() || !active(vote) || !pinsReady() ||
                !quiet(se) || !staticFormat(se) || touchStop.stopping() ||
                !line.matches(se, lineFields, true) || !root.matches(board.gcc, clockFields, true) ||
                (read32(board.gcc, cmd) & 0x800000f3)) return -11;
            mclk = read32(se, master);
            sclk = read32(se, slave);
            if (mclk != targetM || sclk != targetS) return -11;
        }
        step = 5;
        verified = true;
        return 0;
    }

    bool restore(uintptr_t se, uint32_t vote)
    {
        if (!active(vote) || (read32(se, 0x40) & 0x1001)) return false;
        const auto m = read32(se, master), s = read32(se, slave);
        if ((m != initialM && m != (initialM & ~1u) && m != ((initialM & ~dividerMask) | run)) ||
            (s != initialS && s != ((initialS & ~dividerMask) | run))) return false;
        const bool stoppedS = clock(se, slave, initialS);
        const bool stoppedM = clock(se, master, initialM & ~1u);
        if (!stoppedM || !stoppedS) return false;
        const bool format = line.apply(se, lineFields, false);
        if (root.written && (!waitUpdate() || !root.apply(board.gcc, clockFields, false) ||
                             !update())) return false;
        if (!root.matches(board.gcc, clockFields, false) || !active(vote) ||
            !clock(se, master, initialM)) return false;
        return format && read32(se, slave) == initialS && staticFormat(se) &&
               !(read32(board.gcc, cmd) & 0x800000f3);
    }

    void execute(uintptr_t se, uint32_t vote, const Se7State &state, bool useFifo)
    {
        if (snapshot(se, vote, state)) {
            rc = configure(se, vote);
            if (!rc && useFifo) {
                internal = true;
                transfer.execute(se);
            }
            restored = restore(se, vote);
            if (!restored) rc = -5;
        } else {
            rc = parent.valid() ? -16 : -34;
        }
        idle = active(vote) && quiet(se);
        pins = t733_bt_se7_isolated();
        if (!rc && (!idle || !pins)) rc = -11;
    }

    void report() const
    {
        printf("T733 SER7: parent=%u/%u l=%u alpha=%x post=%u\n",
               parent.voted, parent.locked, parent.l, parent.alpha, parent.post);
        printf("T733 SER7: check=%u hw=%u cfg=%x m=%x n=%x d=%x\n",
               check, (root.saved[3] >> 20) & 1, root.saved[3] & 0x371f,
               root.saved[0] & 0xffff, root.saved[1] & 0xffff, root.saved[2] & 0xffff);
        printf("T733 SER7: rc=%d step=%u changed=%x/%x pair=%x/%x verified=%u idle=%u restored=%u pins=%u\n",
               rc, step, root.written, line.written, mclk & dividerMask, sclk & dividerMask,
               unsigned(verified), unsigned(idle), unsigned(restored), unsigned(pins));
        if (internal) transfer.report();
    }
};
#include "T733BtPort.inc"
} // namespace se7
} // namespace

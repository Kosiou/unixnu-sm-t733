// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included only in the secondary board's existing GCC mapping owner.
// The regular snapshots use only the existing GCC mapping.
extern "C" int t733_bt_se7_votes(void)
{
    if (!__atomic_load_n(&touchReady, __ATOMIC_ACQUIRE) || !board.gcc || touchStop.stopping()) {
        return -1;
    }
    // gcc-yupik.c: WRAP_0 M_AHB bit 6, S_AHB bit 7, WRAP0_S7 bit 17.
    const uint32_t v = read32(board.gcc, 0x52008);
    return int(((v >> 6) & 3u) | (((v >> 17) & 1u) << 2));
}

extern "C" void t733_bt_se7_clock(unsigned stage, int expected)
{
    if (stage > 2 || expected < 0 || t733_bt_se7_votes() != expected) {
        printf("T733 SE7: stage=%u clock=-1\n", stage);
        return;
    }
    // gcc-yupik.c, clk-branch.c and clk-rcg2.c. Keep only branch status,
    // AHB gating, RCG2 control, source, divisor, mode and 16-bit M/N/D.
    constexpr uint32_t offset[] = {
        0x17004, 0x17008, 0x1785c, 0x17860, 0x17864, 0x17868, 0x1786c, 0x17870
    };
    constexpr uint32_t mask[] = {
        0xf0000002, 0xf0000002, 0xf0000000, 0x800000f3, 0x371f, 0xffff, 0xffff, 0xffff
    };
    static_assert(sizeof(offset) == sizeof(mask));
    constexpr unsigned n = sizeof(offset) / sizeof(offset[0]);
    uint32_t sample[n] {};
    bool same = true;
    for (unsigned round = 0; round < 2; ++round) {
        for (unsigned i = 0; i < n; ++i) {
            const uint32_t value = read32(board.gcc, offset[i]) & mask[i];
            if (!round) sample[i] = value;
            else if (sample[i] != value) same = false;
        }
    }
    if (!same || t733_bt_se7_votes() != expected) {
        printf("T733 SE7: stage=%u clock=-2\n", stage);
        return;
    }
    printf("T733 SE7: stage=%u clock=0 ahb=%x/%x branch=%x cmd=%x cfg=%x m=%x n=%x d=%x\n",
        stage, sample[0], sample[1], sample[2], sample[3], sample[4], sample[5], sample[6], sample[7]);
}

namespace {
constexpr unsigned se7VoteReg = 0x52008, se7Vote = 1u << 17;
// Queried by the same worker before proceeding to the first power vote.
bool localReleased = true;

bool se7Idle(uint32_t expected)
{
    // The same mapping lives through shutdown. Verify restoration even
    // if the touch worker started stopping during a transfer.
    return (expected & (0xc0 | se7Vote)) == 0xc0 && read32(board.gcc, se7VoteReg) == expected &&
        (read32(board.gcc, 0x17004) & 0xf0000002) == 0 &&
        (read32(board.gcc, 0x17008) & 0xf0000002) == 0x80000002 &&
        (read32(board.gcc, 0x1785c) & 0xf0000000) == 0x80000000 &&
        (read32(board.gcc, 0x17860) & 0x800000f3) == 0x80000000 &&
        !(read32(board.gcc, 0x17864) & 0x371f) &&
        !((read32(board.gcc, 0x17868) | read32(board.gcc, 0x1786c) |
           read32(board.gcc, 0x17870)) & 0xffff);
}

bool se7Clocked(uint32_t expected)
{
    return t733_bt_se7_votes() == 7 && read32(board.gcc, se7VoteReg) == (expected | se7Vote) &&
        !(read32(board.gcc, 0x17004) & 0x80000000) && (read32(board.gcc, 0x17008) & 2) &&
        !(read32(board.gcc, 0x1785c) & 0x80000000) &&
        !(read32(board.gcc, 0x17860) & 0x800000f3) &&
        !(read32(board.gcc, 0x17864) & 0x371f);
}

// FIFO and interrupt status are non-consuming. Never touch the data ports,
// IO samples, IRQ clear registers, DMA descriptors or controller commands.
struct Se7State {
    uint32_t info[9], uart[12], route[11];
};

int se7Read(uintptr_t se, uint32_t expected, Se7State &sample, bool detail)
{
    for (unsigned i = 0; i < 200 && !se7Clocked(expected); ++i) IODelay(1);
    constexpr unsigned offsets[] = {0x68, 0x6c, 0x40, 0x64, 0x258, 0xe24, 0xe28, 0x48, 0x4c};
    constexpr unsigned masks[] = {0xffff, 0xffff, 0x1001, 1, 1, 0x3f3f0000, 0x3f3f0000, 0xfff1, 0xfff1};
    static_assert(sizeof(offsets) == sizeof(masks));
    // UART settings, frame format, manual RFR and packing.
    constexpr unsigned cfg[] = {0x22c, 0x25c, 0x268, 0x26c, 0x280, 0x28c,
                                0x294, 0x2a4, 0x2a8, 0x2ac, 0x254, 0x7c};
    constexpr unsigned bits[] = {3, 3, 0x3ff, 0xffffff, 12, 0x3ff,
                                 0xffffff, 7, 7, 0x80000003, 0x3, 7};
    // Route enables, pending interrupt bits, FIFO word counts and thresholds.
    constexpr unsigned path[] = {0xe18, 0xe1c, 0x614, 0x644, 0x610, 0x640,
                                 0x800, 0x804, 0x80c, 0x810, 0x814};
    constexpr unsigned fields[] = {15, 15, ~0u, ~0u, ~0u, ~0u,
                                   0xfffffff, 0x1ffffff, 63, 63, 63};
    static_assert(sizeof(cfg) == sizeof(bits) && sizeof(cfg) == sizeof(sample.uart));
    static_assert(sizeof(path) == sizeof(fields) && sizeof(path) == sizeof(sample.route));
    static_assert(sizeof(offsets) == sizeof(sample.info));
    for (unsigned pass = 0; pass < 2; ++pass) {
        if (!se7Clocked(expected)) return -60;
        auto readGroup = [&](const auto &regs, const auto &mask, auto &values) {
            for (unsigned i = 0; i < sizeof(regs) / sizeof(regs[0]); ++i) {
                const unsigned v = read32(se, regs[i]) & mask[i];
                if (!pass) values[i] = v;
                else if (values[i] != v) return false;
            }
            return true;
        };
        if (!readGroup(offsets, masks, sample.info)) return -11;
        if (detail) {
            if (sample.info[0] != 0x204 || sample.info[1] != 0x204 || sample.info[2] ||
                sample.info[3] || sample.info[4] || (sample.info[5] >> 16) != 0x2010 ||
                (sample.info[6] >> 16) != 0x2020) return -16;
            if (!readGroup(cfg, bits, sample.uart) || !readGroup(path, fields, sample.route)) return -11;
        }
    }
    return se7Clocked(expected) ? 0 : -11;
}
} // namespace

#include "T733BtSerial.inc"

extern "C" bool t733_bt_se7_released(void)
{
    return localReleased;
}

extern "C" bool t733_bt_se7_identify(bool isolated)
{
    static unsigned once;
    unsigned mode = 0;
    if (!PE_parse_boot_argn("t733-bt-info", &mode, sizeof(mode)) || mode < 2 || mode > 11 ||
        __atomic_exchange_n(&once, 1u, __ATOMIC_ACQ_REL)) return false;
    if (!isolated || t733_bt_se7_votes() != 3) {
        printf("T733 UART7: gate rc=-16 attempted=0 restored=0\n");
        return false;
    }
    // The serving transition is after both display and touch have set
    // their permanent votes. Mode 4 and above may change SE7's local dividers.
    const uint32_t original = read32(board.gcc, se7VoteReg);
    IODeviceMemory *memory = IODeviceMemory::withRange(0x0099c000, 0x4000);
    const IOOptionBits flags = kIOMapAnywhere | kIOMapInhibitCache;
    IOMemoryMap *mapping = memory ? memory->map(mode >= 4 ? flags : (flags | kIOMapReadOnly)) : nullptr;
    if (memory) memory->release();
    const uintptr_t se = mapping ? mapping->getVirtualAddress() : 0;
    if (!se || (se & 4095) || touchStop.stopping() || !se7Idle(original) ||
        (mode >= 4 && !t733_bt_se7_isolated()) || !se7Idle(original)) {
        if (mapping) mapping->release();
        printf("T733 UART7: gate rc=%d attempted=0 restored=0\n", se ? -11 : -12);
        return false;
    }
    Se7State sample {};
    se7::Setup setup {};
    const auto &values = sample.info;
    write32(board.gcc, se7VoteReg, original | se7Vote);
    const int rc = se7Read(se, original, sample, mode >= 3);
    if (!rc && mode >= 4) setup.execute(se, original, sample, mode >= 5);
    const uint32_t current = read32(board.gcc, se7VoteReg);
    if ((current & se7Vote) && (!setup.internal || !(read32(se, se7::fifo::status) & 0x1001)))
        write32(board.gcc, se7VoteReg, current & ~se7Vote);
    for (unsigned i = 0; i < 200 && !se7Idle(original); ++i) IODelay(1);
    const bool restored = se7Idle(original);
    localReleased = restored && (!setup.step || (setup.restored && setup.idle)) &&
                    (!setup.transfer.step || setup.transfer.restored);
    mapping->release();
    printf("T733 UART7: gate rc=%d attempted=1 restored=%u\n", rc, unsigned(restored));
    if (!rc && mode >= 4) setup.report();
    if (rc || !restored) return false;
    printf("T733 UART7: fw=%x/%x active=%x fifo_off=%u dma=%u tx=%x rx=%x clk=%x/%x\n",
        values[0], values[1], values[2], values[3], values[4], values[5] >> 16, values[6] >> 16,
        values[7], values[8]);
    if (mode >= 3) {
        const auto &u = sample.uart;
        const auto &r = sample.route;
        printf("T733 UART7: loop=%x tx=%x/%u/%u rx=%x/%u/%u parity=%x/%x rfr=%x gran=%u sel=%x\n",
            u[0], u[1], u[2], u[3], u[4], u[5], u[6], u[7], u[8], u[9], u[10], u[11]);
        printf("T733 UART7: gsi=%x irq=%x enable=%x/%x pending=%x/%x queued=%u/%u water=%u/%u/%u\n",
            r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9], r[10]);
    }
    return mode >= 6 && !setup.rc && setup.verified && setup.restored &&
           setup.internal && !setup.transfer.rc && setup.transfer.matched &&
           setup.transfer.restored && t733_bt_se7_isolated();
}

// Open the idle engine only after the power sequence. The sole WLAN
// service worker owns this zero-initialized object for the whole exchange.
// No timer, deferred call or separate IRQ can race close().
namespace {
using t733::bluetooth::PortState;
struct HciSession {
    IOMemoryMap *mapping;
    uintptr_t se;
    uint32_t original;
    se7::Setup setup;
    se7::hci::Port port;
    bool live;

    bool clocked() const
    {
        se7::Parent parent {};
        parent.get();
        return parent.valid() && se7::Setup::active(original) &&
               setup.root.matches(board.gcc, se7::clockFields, true) &&
               !(read32(board.gcc, se7::cmd) & 0x800000f3) &&
               setup.line.matches(se, se7::lineFields, true);
    }

    PortState settle(int result)
    {
        if (result == se7::hci::Port::more) return PortState::Pending;
        live = false;
        // Keep identification, standard commands and hardware release
        // separate. A failed read does not by itself prevent a handoff.
        if (port.caps.attempted) {
            port.caps.rc = result;
            result = 0;
        }
        bool restored = true;
        if (port.started) {
            port.restored = port.finish(se);
            port.empty = se7::quiet(se);
            restored = port.restored && port.empty;
            if (!result && (port.wire.aborted || port.discard)) result = -5;
        }
        if (setup.step) {
            setup.restored = setup.restore(se, original);
            if (!setup.restored || !se7::quiet(se)) restored = false;
        }
        const uint32_t current = read32(board.gcc, se7VoteReg);
        if ((current & se7Vote) && (!port.started || !(read32(se, se7::fifo::status) & 0x1001)))
            write32(board.gcc, se7VoteReg, current & ~se7Vote);
        for (unsigned i = 0; i < 200 && !se7Idle(original); ++i) IODelay(1);
        const bool gate = se7Idle(original);
        mapping->release();
        mapping = nullptr;
        se = 0;
        localReleased = restored && gate;
        if (!result && !localReleased) result = -5;
        port.report(result, setup.check, setup.verified, setup.restored, gate);
        return localReleased ? PortState::Released : PortState::Unsafe;
    }

    PortState begin(unsigned mode, uint64_t now)
    {
        IODeviceMemory *memory = IODeviceMemory::withRange(0x0099c000, 0x4000);
        mapping = memory ? memory->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
        if (memory) memory->release();
        se = mapping ? mapping->getVirtualAddress() : 0;
        original = read32(board.gcc, se7VoteReg);
        if (!se || (se & 4095) || touchStop.stopping() || !se7Idle(original) ||
            !t733_bt_signal(t733::bluetooth::Signal::Powered) || !se7Idle(original)) {
            if (mapping) mapping->release();
            mapping = nullptr;
            port.report(se ? -11 : -12, 0, false, false, false);
            se = 0;
            return PortState::Released;
        }
        setup.external = true;
        port.extended = mode >= 8;
        port.spaced = mode >= 10;
        port.caps.limit = mode >= 11 ? se7::hci::queryCount :
                          mode >= 9 ? se7::hci::startupCount : se7::hci::readCount;
        Se7State state {};
        localReleased = false;
        live = true;
        write32(board.gcc, se7VoteReg, original | se7Vote);
        const int rc = se7Read(se, original, state, true);
        if (rc) return settle(rc);
        if (!setup.snapshot(se, original, state)) return settle(-16);
        const int configured = setup.configure(se, original);
        if (configured) return settle(configured);
        return settle(port.open(se, now));
    }
};
static HciSession session;
} // namespace

extern "C" PortState t733_bt_hci_version(uint64_t now)
{
    static unsigned once;
    unsigned mode = 0;
    if (__atomic_exchange_n(&once, 1u, __ATOMIC_ACQ_REL)) return PortState::Unsafe;
    if (!PE_parse_boot_argn("t733-bt-info", &mode, sizeof(mode)) || mode < 7 || mode > 11 ||
        !localReleased || t733_bt_se7_votes() != 3 ||
        !t733_bt_signal(t733::bluetooth::Signal::Powered)) {
        session.port.report(-16, 0, false, false, false);
        return localReleased ? PortState::Released : PortState::Unsafe;
    }
    return session.begin(mode, now);
}

extern "C" PortState t733_bt_hci_poll(uint64_t now, bool stop)
{
    if (!session.live) return PortState::Unsafe;
    return session.settle(session.port.poll(session.se, now, stop, !stop && session.clocked()));
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included by the owner of the boot-lifetime GCC window. The snapshots are read only.
#include <libkern/c++/OSIterator.h>
#include <libkern/c++/OSSymbol.h>

namespace ampSe1 {
// No matching notifications, class loads, service creation or waits.
// An absent iterator is reported separately from a successful enumeration.
static void audioClasses(unsigned stage)
{
    const char *names[] = {"IOAudio2Device", "IOAudio2DeviceUserClient"};
    unsigned symbols = 0, present = 0, bytes[2] {}, counts[2] {};
    for (unsigned i = 0; i < 2; ++i) {
        const OSSymbol *name = OSSymbol::withCString(names[i]);
        if (!name) continue;
        symbols |= 1u << i;
        const OSMetaClass *meta = OSMetaClass::getMetaClassWithName(name);
        if (meta) {
            present |= 1u << i;
            bytes[i] = meta->getClassSize();
            counts[i] = meta->getInstanceCount();
        }
        name->release();
    }
    OSDictionary *match = IOService::serviceMatching(names[0]);
    OSIterator *it = match ? IOService::getMatchingServices(match) : nullptr;
    unsigned seen = 0;
    if (it) while (seen < 32 && it->getNextObject()) ++seen;
    const unsigned state = unsigned(match != nullptr) | unsigned(it != nullptr) << 1 |
                           unsigned(it && it->isValid() && seen < 32) << 2;
    if (it) it->release();
    if (match) match->release();
    printf("T733 AMP family stage=%u symbols=%x present=%x bytes=%u/%u instances=%u/%u lookup=%x seen=%u\n",
           stage, symbols, present, bytes[0], bytes[1], counts[0], counts[1], state, seen);
}
} // namespace ampSe1

extern "C" void t733_amp_clock(unsigned stage)
{
    if (stage > 2) return;
    const bool mapped = __atomic_load_n(&touchReady, __ATOMIC_ACQUIRE) &&
                        board.gcc && !touchStop.stopping();
    constexpr uint32_t regs[] = {0x52008, 0x17004, 0x17008, 0x1713c,
                                 0x17140, 0x17144, 0x17148, 0x1714c, 0x17150};
    constexpr uint32_t masks[] = {0x8c0, 0xf0000002, 0xf0000002, 0xf0000000,
                                  0x800000f3, 0x371f, 0xffff, 0xffff, 0xffff};
    static_assert(sizeof(regs) == sizeof(masks));
    constexpr unsigned count = sizeof(regs) / sizeof(*regs);
    uint32_t v[count] {};
    unsigned changed = 0;
    if (mapped) {
        for (unsigned i = 0; i < count; ++i) v[i] = read32(board.gcc, regs[i]) & masks[i];
        for (unsigned i = 0; i < count; ++i)
            if (v[i] != (read32(board.gcc, regs[i]) & masks[i])) changed |= 1u << i;
        if (touchStop.stopping()) changed |= 1u << count;
    }
    const unsigned votes = ((v[0] >> 6) & 3u) | ((v[0] >> 9) & 4u);
    printf("T733 AMP clock stage=%u mapped=%u changed=%x votes=%x master=%x slave=%x gate=%x rcg=%x cfg=%x m=%x n=%x d=%x\n",
           stage, unsigned(mapped), changed, votes, v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8]);
    unsigned mode = 0;
    if (stage != 1 && PE_parse_boot_argn("t733-amp-info", &mode, sizeof(mode)) && mode == 3)
        ampSe1::audioClasses(stage);
}

extern "C" bool t733_amp_isolated(void);
namespace ampSe1 {
constexpr unsigned ap = 0x52008, enable = 1u << 11;

// The display and touch workers have already established the AHB votes.
// The radio worker does not run its SE7 clock operation concurrently.
bool matches(unsigned original, bool on)
{
    const unsigned status = on ? 0 : 0x80000000;
    const auto gcc = board.gcc;
    return (original & (0xc0 | enable)) == 0xc0 &&
           read32(gcc, ap) == (original | (on ? enable : 0)) &&
           (read32(gcc, 0x17004) & 0xf0000002) == 0 &&
           (read32(gcc, 0x17008) & (on ? 2u : 0xf0000002u)) == (on ? 2u : 0x80000002u) &&
           (read32(gcc, 0x1713c) & 0xf0000000) == status &&
           (read32(gcc, 0x17140) & 0x800000f3) == status &&
           !(read32(gcc, 0x17144) & 0x371f) &&
           !((read32(gcc, 0x17148) | read32(gcc, 0x1714c) | read32(gcc, 0x17150)) & 0xffff);
}

struct Sample {
    // Read the protocol, command/busy flags, interface mode, FIFO geometry,
    // clock enables and route masks. Never read a data port, pin or DMA buffer.
    uint32_t value[23] {};
    int observe(uintptr_t se, unsigned original, bool details)
    {
        constexpr unsigned offsets[] = {0x68, 0x6c, 0x40, 0x64, 0x258, 0xe24, 0xe28,
                                        0x48, 0x4c, 0xe18, 0xe1c,
                                        0x7c, 0x278, 0x610, 0x640, 0x614, 0x644, 0x800, 0x804,
                                        0x80c, 0x810, 0x814, 0x254};
        constexpr unsigned masks[] = {0xffff, 0xffff, 0x1001, 1, 1, 0x3fff0000, 0x3fff0000,
                                      0xfff1, 0xfff1, 15, 15,
                                      7, 0x3fffffff, ~0u, ~0u, ~0u, ~0u, 0xfffffff, 0x1ffffff,
                                      63, 63, 63, 3};
        static_assert(sizeof(offsets) == sizeof(masks) && sizeof(value) == sizeof(masks));
        for (unsigned i = 0; i < 200 && !matches(original, true); ++i) IODelay(1);
        for (unsigned pass = 0; pass < 2; ++pass) {
            if (touchStop.stopping() || !t733_amp_isolated() || !matches(original, true)) return -60;
            const unsigned count = details ? sizeof(offsets)/sizeof(*offsets) : 11;
            for (unsigned i = 0; i < count; ++i) {
                if (i == 11 && (value[0] != 0x303 || value[1] != 0x303 || value[2] ||
                                value[3] || value[4])) return -16;
                const unsigned v = read32(se, offsets[i]) & masks[i];
                if (!pass) value[i] = v;
                else if (v != value[i]) return -11;
            }
        }
        return matches(original, true) && t733_amp_isolated() ? 0 : -11;
    }
};
} // namespace ampSe1

// A negative observation does not constitute an outstanding transfer. No
// command is issued. Always remove our own branch vote before returning.
extern "C" bool t733_amp_controller(void)
{
    static unsigned once;
    unsigned mode = 0;
    if (!PE_parse_boot_argn("t733-amp-info", &mode, sizeof(mode)) || (mode != 2 && mode != 3) ||
        __atomic_exchange_n(&once, 1u, __ATOMIC_ACQ_REL)) return true;
    if (!__atomic_load_n(&touchReady, __ATOMIC_ACQUIRE) || !board.gcc ||
        touchStop.stopping() || !t733_amp_isolated()) {
        printf("T733 AMP gates rc=-16 attempted=0 released=1 restored=0\n");
        return true;
    }
    const unsigned original = read32(board.gcc, ampSe1::ap);
    IODeviceMemory *memory = IODeviceMemory::withRange(0x00984000, 0x4000);
    IOMemoryMap *map = memory ? memory->map(kIOMapAnywhere | kIOMapInhibitCache | kIOMapReadOnly) : nullptr;
    if (memory) memory->release();
    const uintptr_t se = map ? map->getVirtualAddress() : 0;
    if (!se || (se & 4095) || !ampSe1::matches(original, false) || touchStop.stopping() ||
        !t733_amp_isolated() || !ampSe1::matches(original, false)) {
        if (map) map->release();
        printf("T733 AMP gates rc=%d attempted=0 released=1 restored=0\n", se ? -11 : -12);
        return true;
    }
    ampSe1::Sample sample {};
    write32(board.gcc, ampSe1::ap, original | ampSe1::enable);
    const int rc = sample.observe(se, original, mode == 3);
    const unsigned now = read32(board.gcc, ampSe1::ap);
    if (now & ampSe1::enable) write32(board.gcc, ampSe1::ap, now & ~ampSe1::enable);
    for (unsigned i = 0; i < 200 && !ampSe1::matches(original, false); ++i) IODelay(1);
    const bool released = !(read32(board.gcc, ampSe1::ap) & ampSe1::enable);
    const bool restored = released && ampSe1::matches(original, false);
    map->release();
    printf("T733 AMP gates rc=%d attempted=1 released=%u restored=%u\n",
           rc, unsigned(released), unsigned(restored));
    const auto &v = sample.value;
    if (!rc && restored) {
        printf("T733 AMP controller fw=%x/%x active=%x fifo_off=%u dma=%u tx=%x rx=%x clk=%x/%x events=%x irq=%x\n",
               v[0], v[1], v[2], v[3], v[4], v[5] >> 16, v[6] >> 16, v[7], v[8], v[9], v[10]);
        if (mode == 3)
            printf("T733 AMP bus sel=%u scl=%x pending=%x/%x enable=%x/%x words=%u/%u marks=%u/%u/%u byte=%u\n",
                   v[11], v[12], v[13], v[14], v[15], v[16], v[17], v[18], v[19], v[20], v[21], v[22]);
    }
    return released;
}

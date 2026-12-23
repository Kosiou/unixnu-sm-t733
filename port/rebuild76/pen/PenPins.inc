// SPDX-License-Identifier: BSD-2-Clause-Patent
// Board-specific code in the existing T733Tlmm.cpp translation unit.
// GPIO38 (flash enable) is sampled only. Never select the boot address.
namespace {
constexpr unsigned kPenLines[4] = {38, 39, 52, 53};
constexpr unsigned kPenOutput = 1u << 9;
constexpr unsigned kPenFunction = 15u << 2;
struct PenPad {
    unsigned cfg, io, intr;
};
static PenPad savedPen[4];
static uintptr_t penGcc;
static bool penClaimed;
// Only the radio owner changes this flag. Keep the TLMM reservations
// through the final regulator readback, even after GPIO I/O has stopped.
static bool penPinsHeld;

static unsigned penClock(uintptr_t gcc, unsigned offset)
{
    const unsigned result = *reinterpret_cast<volatile uint32_t *>(gcc + offset);
    __asm__ volatile("dmb oshld" ::: "memory");
    return result;
}

static bool penClockIdle(unsigned vote, unsigned branch)
{
    // GCC_QUPV3_WRAP1_S5_CLK must have no APSS vote and report CLK_OFF.
    return !(vote & (1u << 27)) && (branch & (1u << 31)) && !(branch & 1u);
}

static bool penNormal(unsigned cfg, unsigned io)
{
    return !(cfg & kPenFunction) && !(io & 1u) && (!(cfg & kPenOutput) || !(io & 2u));
}

static unsigned releasedConfig(unsigned index)
{
    // 2 mA, GPIO, pull-up, output disabled. Preserve unrelated high bits.
    return (savedPen[index + 2].cfg & ~0x3ffu) | 3u;
}
} // namespace

extern "C" int t733_pen_prepare(void *context)
{
    uintptr_t gcc = reinterpret_cast<uintptr_t>(context);
    if (!gcc || !ready(53)) {
        return -6;
    }
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    if (penClaimed || penPinsHeld) {
        IOSimpleLockUnlockEnableInterrupt(lock, state);
        return -16;
    }
    const unsigned vote = penClock(gcc, 0x52008);
    const unsigned branch = penClock(gcc, 0x185fc);
    unsigned busy = 0;
    for (unsigned i = 0; i < 4; ++i) {
        unsigned pin = kPenLines[i];
        savedPen[i] = {read(pin, 0), read(pin, 4), read(pin, 8)};
        if (pins[pin].handler || pins[pin].penReserved || (savedPen[i].intr & kEnable)) {
            busy |= 1u << i;
        }
    }
    int result = 0;
    if (busy || !penClockIdle(vote, branch)) {
        result = -16;
    } else if (!penNormal(savedPen[0].cfg, savedPen[0].io)) {
        result = -1;
    } else if (savedPen[1].cfg & (kPenFunction | kPenOutput)) {
        result = -22;
    }
    for (unsigned i = 2; !result && i < 4; ++i) {
        const unsigned cfg = savedPen[i].cfg;
        if ((cfg & kPenOutput) || (cfg & kPenFunction) > (1u << 2)) {
            result = -22;
        } else if (!(savedPen[i].io & 1u)) {
            result = -11;
        }
    }
    if (!result) {
        for (unsigned pin : kPenLines) {
            pins[pin].penReserved = true;
        }
        penGcc = gcc;
        penClaimed = true;
        penPinsHeld = true;
        // Release both pads before changing either output latch. No
        // data or clock transition is requested during pin selection.
        for (unsigned i = 0; i < 2; ++i) {
            write(52 + i, 0, releasedConfig(i));
        }
        for (unsigned i = 0; i < 2; ++i) {
            write(52 + i, 4, savedPen[i + 2].io & ~2u);
            if (read(52 + i, 0) != releasedConfig(i) || (read(52 + i, 4) & 2u)) {
                result = -5;
            }
        }
    }
    IOSimpleLockUnlockEnableInterrupt(lock, state);
    printf("T733 pen: handoff vote=%x branch=%x busy=%x result=%d\n", vote, branch, busy, result);
    printf("T733 pen: pads fwe=%x/%x irq=%x/%x sda=%x/%x scl=%x/%x\n",
        savedPen[0].cfg, savedPen[0].io & 3, savedPen[1].cfg, savedPen[1].io & 3,
        savedPen[2].cfg, savedPen[2].io & 3, savedPen[3].cfg, savedPen[3].io & 3);
    return result;
}

// Only the pen worker may touch reserved bus lines. Never hold the TLMM
// interrupt lock across I2C transfers. OE is the sole per-bit change.
extern "C" void t733_pen_drive(void *, unsigned line, bool low)
{
    if (penClaimed && line < 2) {
        write(52 + line, 0, releasedConfig(line) | (low ? kPenOutput : 0u));
    }
}

extern "C" int t733_pen_read(void *, unsigned line)
{
    return penClaimed && line < 2 ? static_cast<int>(read(52 + line, 4) & 1) : -22;
}

extern "C" bool t733_pen_owned(void)
{
    if (!penClaimed || !penClockIdle(penClock(penGcc, 0x52008), penClock(penGcc, 0x185fc)) ||
        !penNormal(read(38, 0), read(38, 4))) {
        return false;
    }
    for (unsigned i = 0; i < 2; ++i) {
        if (read(52 + i, 0) != releasedConfig(i) || (read(52 + i, 4) & 2u)) {
            return false;
        }
    }
    return true;
}

extern "C" int t733_pen_arm(T733TlmmHandler handler)
{
    return registerIrq(39, T733_TLMM_LEVEL_LOW, handler, nullptr, true);
}

extern "C" bool t733_pen_restore(void)
{
    if (!penClaimed) {
        return true;
    }
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    // Before registration IRQ39 was a GPIO input with interrupts disabled.
    // Restore only our own level-low setup. A foreign configuration is a
    // failed handoff even if both serial pads are already back to normal.
    bool irqOwned = true;
    if (pins[39].handler) {
        const unsigned cfg = savedPen[1].cfg & ~(kPenFunction | kPenOutput | 3u);
        const unsigned intr = (savedPen[1].intr & ~0xffu) | kApps | kRaw;
        irqOwned = pins[39].penReserved && pins[39].trigger == T733_TLMM_LEVEL_LOW &&
            read(39, 0) == cfg && (read(39, 8) & ~kEnable) == intr;
        if (irqOwned) {
            mask(39);
            ack(39);
            write(39, 8, savedPen[1].intr);
            write(39, 0, savedPen[1].cfg);
        }
        pins[39].handler = nullptr;
        pins[39].context = nullptr;
    }
    const bool irqRestored = irqOwned && read(39, 0) == savedPen[1].cfg &&
        read(39, 8) == savedPen[1].intr;
    const bool idle = penClockIdle(penClock(penGcc, 0x52008), penClock(penGcc, 0x185fc));
    unsigned restored = 0;
    for (unsigned i = 0; i < 2; ++i) {
        const unsigned pin = i + 52;
        // If the pad was taken over, do not reconfigure its new owner.
        if (!idle || !pins[pin].penReserved || pins[pin].handler ||
            read(pin, 8) != savedPen[i + 2].intr ||
            (read(pin, 0) & ~kPenOutput) != releasedConfig(i)) {
            continue;
        }
        write(pin, 0, releasedConfig(i));
        write(pin, 4, (read(pin, 4) & ~2u) | (savedPen[i + 2].io & 2u));
        write(pin, 0, savedPen[i + 2].cfg);
        if (read(pin, 0) == savedPen[i + 2].cfg &&
            read(pin, 8) == savedPen[i + 2].intr &&
            !((read(pin, 4) ^ savedPen[i + 2].io) & 2u)) {
            restored |= 1u << i;
        }
    }
    const bool normal = read(38, 0) == savedPen[0].cfg && read(38, 8) == savedPen[0].intr &&
        penNormal(savedPen[0].cfg, read(38, 4));
    const bool ok = restored == 3 && irqRestored && normal;
    penClaimed = false;
    IOSimpleLockUnlockEnableInterrupt(lock, state);
    printf("T733 pen: restored lines=%x\n", restored);
    if (!ok) {
        printf("T733 pen: handoff failed idle=%u irq=%u normal=%u\n",
            unsigned(idle), unsigned(irqRestored), unsigned(normal));
    }
    return ok;
}

// The radio owner calls this only after the input thread published quiet,
// all issued commands were cleaned up and the original rail was verified.
extern "C" bool t733_pen_release_pins(void)
{
    if (!penPinsHeld) {
        return true;
    }
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    bool ok = !penClaimed && penClockIdle(penClock(penGcc, 0x52008), penClock(penGcc, 0x185fc));
    for (unsigned i = 0; i < 4 && ok; ++i) {
        const unsigned pin = kPenLines[i];
        ok = pins[pin].penReserved && !pins[pin].handler && read(pin, 0) == savedPen[i].cfg &&
            read(pin, 8) == savedPen[i].intr && !((read(pin, 4) ^ savedPen[i].io) & 2u);
    }
    if (ok) {
        for (unsigned pin : kPenLines) {
            pins[pin].penReserved = false;
        }
        penPinsHeld = false;
        penGcc = 0;
    }
    IOSimpleLockUnlockEnableInterrupt(lock, state);
    if (!ok) {
        printf("T733 pen: pin release failed\n");
    }
    return ok;
}

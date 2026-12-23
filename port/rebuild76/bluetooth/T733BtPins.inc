// SPDX-License-Identifier: BSD-2-Clause-Patent
// In the lifetime TLMM owner. The caller is the existing WLAN worker.
// The observation path never claims pins. No UART samples or IRQ ACKs.
#include "T733BtLink.h"
extern "C" int t733_bt_se7_votes(void);
extern "C" void t733_bt_se7_clock(unsigned stage, int expected);
extern "C" bool t733_bt_se7_identify(bool isolated);

// Repeat the pin preconditions at the controller boundary. Never sample
// UART data, and do not hold the TLMM lock across any clock transition.
extern "C" bool t733_bt_se7_isolated(void)
{
    if (!ready(86)) return false;
    constexpr unsigned pinsToCheck[] = {28, 29, 30, 31, 84, 85, 86};
    constexpr uint32_t oe = 1u << 9, mux = 15u << 2;
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    bool ok = true;
    for (auto pin : pinsToCheck) {
        const auto cfg = read(pin, 0);
        const auto intr = read(pin, 8);
        if (pins[pin].handler || pins[pin].penReserved || pins[pin].btReserved || (intr & kEnable) ||
            (cfg & (mux | oe)) != (pin == 84 ? oe : 0) ||
            (pin == 84 && (read(pin, 4) & 3u) != 3u) ||
            (pin == 85 && (read(pin, 4) & 1u)) ||
            (pin == 86 && !(read(pin, 4) & 1u)) ||
            cfg != read(pin, 0) || intr != read(pin, 8)) {
            ok = false;
            break;
        }
    }
    IOSimpleLockUnlockEnableInterrupt(lock, state);
    return ok;
}

#include "T733BtReset.inc"

extern "C" bool t733_bt_observe(unsigned stage)
{
    if (stage > 2) {
        return false;
    }
    // Fields have one bit per pin, except mux (one nibble per pin).
    // CTS, RTS, TX, RX, WL_EN, BT_EN, SW_CTRL.
    constexpr unsigned lines[] = {28, 29, 30, 31, 84, 85, 86};
    unsigned mux = 0, outputs = 0, irq = 0, owned = 0;
    unsigned valid = 0, high = 0, latch = 0, changed = 0;
    const bool mapped = ready(86);
    int votes = t733_bt_se7_votes();
    if (mapped) {
        IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
        for (unsigned n = 0; n < sizeof(lines) / sizeof(lines[0]); ++n) {
            const unsigned pin = lines[n], bit = 1u << n;
            const unsigned cfg = read(pin, 0);
            const unsigned function = (cfg >> 2) & 15u;
            const unsigned intr = read(pin, 8);
            mux |= function << (n * 4);
            outputs |= (cfg & (1u << 9)) ? bit : 0;
            irq |= (intr & kEnable) ? bit : 0;
            owned |= pins[pin].handler ? bit : 0;
            // GPIO84 and GPIO85 can also be USB PHY signals. Only the
            // GPIO function with no interrupt owner has a usable level.
            unsigned io = 0;
            const bool control = n >= 4 && !function && !((irq | owned) & bit);
            if (control) {
                io = read(pin, 4) & 3u;
            }
            if (cfg != read(pin, 0) || intr != read(pin, 8) ||
                (control && io != (read(pin, 4) & 3u))) {
                changed |= bit;
            } else if (control) {
                valid |= bit;
                high |= (io & 1u) ? bit : 0;
                latch |= (io & 2u) ? (outputs & bit) : 0;
            }
        }
        IOSimpleLockUnlockEnableInterrupt(lock, state);
    }
    if (votes != t733_bt_se7_votes()) {
        votes = -2;
    }
    printf("T733 BT: stage=%u mapped=%u votes=%d mux=%x out=%x irq=%x owner=%x "
           "valid=%x high=%x latch=%x changed=%x\n",
           stage, unsigned(mapped), votes, mux, outputs, irq, owned, valid, high, latch, changed);
    t733_bt_se7_clock(stage, votes);
    if (stage == 1) {
        // Only after WLAN reached its serving state and while all four
        // serial lines and BT_EN are unused GPIO inputs. No pin writes.
        return t733_bt_se7_identify(mapped && votes == 3 && !mux && outputs == 0x10 &&
            !irq && !owned && valid == 0x70 && high == 0x50 && latch == 0x10 && !changed);
    }
    return false;
}

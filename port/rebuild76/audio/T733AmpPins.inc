// SPDX-License-Identifier: BSD-2-Clause-Patent
// Runs in the TLMM owner. Do not claim an interrupt or read a serial pin.
extern "C" bool t733_amp_isolated(void)
{
    if (!ready(55)) return false;
    constexpr unsigned list[] = {4, 5, 6, 55};
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    bool isolated = true;
    for (auto pin : list) {
        const auto cfg = read(pin, 0), intr = read(pin, 8);
        // WPSS85 handed both data pins over as unpulled GPIO inputs.
        // RESET and IRQ were both pulled down and sampled low.
        if (pins[pin].handler || pins[pin].penReserved || pins[pin].btReserved ||
            (intr & kEnable) || (cfg & 0x3ffu) != unsigned(pin >= 6) ||
            (pin >= 6 && (read(pin, 4) & 1u)) || cfg != read(pin, 0) ||
            intr != read(pin, 8) || (pin >= 6 && (read(pin, 4) & 1u))) {
            isolated = false;
            break;
        }
    }
    IOSimpleLockUnlockEnableInterrupt(lock, state);
    return isolated;
}

extern "C" void t733_amp_pins(unsigned stage)
{
    if (stage > 2) return;
    constexpr unsigned list[] = {4, 5, 6, 55}; // SE1 pair, common RESET and IRQ
    const bool mapped = ready(55);
    unsigned mux = 0, outputs = 0, irq = 0, owner = 0, changed = 0;
    unsigned pull = 0, drive = 0, valid = 0, high = 0, latch = 0;
    if (mapped) {
        IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
        for (unsigned i = 0; i < sizeof(list)/sizeof(*list); ++i) {
            const unsigned pin = list[i], bit = 1u << i;
            const uint32_t cfg = read(pin, 0), intr = read(pin, 8);
            const unsigned function = (cfg >> 2) & 15;
            mux |= function << (4*i);
            pull |= (cfg & 3) << (2*i);
            drive |= ((cfg >> 6) & 7) << (3*i);
            if (cfg & (1u << 9)) outputs |= bit;
            if (intr & kEnable) irq |= bit;
            if (pins[pin].handler || pins[pin].penReserved || pins[pin].btReserved) owner |= bit;
            const bool control = i >= 2 && !function && !((irq | owner) & bit);
            const unsigned io = control ? (read(pin, 4) & 3) : 0;
            if (cfg != read(pin, 0) || intr != read(pin, 8) ||
                (control && (read(pin, 4) & 3) != io)) changed |= bit;
            else if (control) {
                valid |= bit;
                if (io & 1) high |= bit;
                if (io & 2) latch |= outputs & bit;
            }
        }
        IOSimpleLockUnlockEnableInterrupt(lock, state);
    }
    printf("T733 AMP pins stage=%u mapped=%u changed=%x mux=%x out=%x irq=%x owner=%x pull=%x drive=%x valid=%x high=%x latch=%x\n",
           stage, unsigned(mapped), changed, mux, outputs, irq, owner, pull, drive, valid, high, latch);
}

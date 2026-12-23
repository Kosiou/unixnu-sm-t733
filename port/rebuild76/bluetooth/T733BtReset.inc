// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included in the board's single TLMM mapping. Reserve only the serial
// pins and BT_EN. WL_EN and SW_CTRL remain read-only inputs to the guard.
namespace btreset {
constexpr unsigned enable = 85, mux = 15u << 2, oe = 1u << 9;
constexpr unsigned lines[] = {28, 29, 30, 31, enable};
constexpr unsigned count = sizeof(lines) / sizeof(lines[0]);
constexpr unsigned uartCount = count - 1;
// CTS, RTS, TX, RX. The active qup07 groups use 2mA on this board.
constexpr unsigned bias[] = {0, 1, 3, 0};
static_assert(sizeof(bias) / sizeof(bias[0]) == uartCount);
struct State {
    uint32_t cfg[count], intr[count], latch;
    bool owned;
    unsigned connected;

    uint32_t low() const
    {
        // Stock bt_en_sleep: GPIO, pull-down, 2 mA, held low.
        return (cfg[count - 1] & ~0x3ffu) | oe | 1u;
    }

    bool same(unsigned i, uint32_t expected) const
    {
        const auto pin = lines[i];
        return !pins[pin].handler && !pins[pin].penReserved &&
               pins[pin].btReserved == owned && !(intr[i] & kEnable) &&
               read(pin, 8) == intr[i] && read(pin, 0) == expected;
    }

    bool matches(bool driven) const
    {
        if (connected) return false;
        for (unsigned i = 0; i < count; ++i)
            if (!same(i, driven && lines[i] == enable ? low() : cfg[i])) return false;
        return (read(enable, 4) & 3u) == (driven ? 0u : latch);
    }

    uint32_t active(unsigned i) const
    {
        return (cfg[i] & ~0x3ffu) | (1u << 2) | bias[i];
    }

    bool powered(bool attached) const
    {
        if (!owned || connected != (attached ? 15u : 0u) ||
            !same(uartCount, low()) || (read(enable, 4) & 3u) != 3u || !wlan()) return false;
        for (unsigned i = 0; i < uartCount; ++i)
            if (!same(i, attached ? active(i) : cfg[i])) return false;
        return true;
    }

    bool raise()
    {
        if (!owned || !matches(true) || !wlan()) return false;
        write(enable, 4, read(enable, 4) | 2u);
        return (read(enable, 4) & 2u) && same(uartCount, low());
    }

    bool lower()
    {
        if (!owned || !same(uartCount, low())) return false;
        if (read(enable, 4) & 2u) write(enable, 4, read(enable, 4) & ~2u);
        return !(read(enable, 4) & 2u) && same(uartCount, low());
    }

    // Route RTS last. Disconnect it first, while both controller
    // interrupt routes are still masked. Never write a serial latch.
    bool route(bool attach)
    {
        constexpr unsigned order[] = {0, 3, 2, 1};
        if (!owned || (attach && !powered(false))) return false;
        bool ok = true;
        for (unsigned pos = 0; pos < uartCount; ++pos) {
            const unsigned i = order[attach ? pos : uartCount - pos - 1], bit = 1u << i;
            if (!attach && !(connected & bit)) continue;
            if (!attach && same(i, cfg[i])) { connected &= ~bit; continue; }
            if (!same(i, attach ? cfg[i] : active(i))) {
                if (attach) return false;
                ok = false;
                continue;
            }
            if (attach) connected |= bit;
            const uint32_t next = attach ? active(i) : cfg[i];
            write(lines[i], 0, next);
            if (!same(i, next)) {
                if (attach) return false;
                ok = false;
            } else if (!attach) connected &= ~bit;
        }
        return attach ? powered(true) : ok && !connected;
    }

    static bool wlan()
    {
        constexpr unsigned controls[] = {84, 86};
        for (unsigned pin : controls) {
            const auto c = read(pin, 0), a = read(pin, 8);
            if (pins[pin].handler || pins[pin].penReserved || pins[pin].btReserved ||
                (a & kEnable) || (c & (oe | mux)) != (pin == 84 ? oe : 0u) ||
                (read(pin, 4) & (pin == 84 ? 3u : 1u)) != (pin == 84 ? 3u : 1u) ||
                read(pin, 0) != c || read(pin, 8) != a) return false;
        }
        return true;
    }

    bool claim()
    {
        if (owned || !wlan()) return false;
        for (unsigned i = 0; i < count; ++i) {
            cfg[i] = read(lines[i], 0);
            intr[i] = read(lines[i], 8);
            if (cfg[i] & (mux | oe)) return false;
        }
        latch = read(enable, 4) & 2u;
        if (!matches(false) || !wlan()) return false;
        for (auto pin : lines) pins[pin].btReserved = true;
        owned = true;
        // Preload the output latch before enabling the driver.
        if (latch) write(enable, 4, read(enable, 4) & ~2u);
        if ((read(enable, 4) & 3u) || !same(count - 1, cfg[count - 1])) return false;
        write(enable, 0, low());
        return matches(true) && wlan();
    }

    bool release()
    {
        if (!owned) return true;
        if (connected) return false;
        // Undo only our changes. Never put back a high latch until the
        // pad has returned to its original high-impedance input state.
        if (same(count - 1, low()) && !(read(enable, 4) & 2u))
            write(enable, 0, cfg[count - 1]);
        if (!same(count - 1, cfg[count - 1])) return false;
        if (latch && !(read(enable, 4) & 2u))
            write(enable, 4, read(enable, 4) | 2u);
        if (!matches(false)) return false;
        for (auto pin : lines) pins[pin].btReserved = false;
        owned = false;
        return true;
    }
};
static State reset;
} // namespace btreset

// Called only by the WLAN owner. Do not keep this lock across a delay,
// serial transfer or RSC operation. Always allow release after a stop.
extern "C" bool t733_bt_reset_low(unsigned phase)
{
    if (!ready(86)) return false;
    auto &pad = btreset::reset;
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    bool result = false;
    switch (phase) {
        case 0: result = pad.release(); break;
        case 1: result = pad.claim(); break;
        case 2: result = pad.owned && pad.matches(true) && pad.wlan(); break;
        case 3: result = pad.owned && pad.matches(true); break;
    }
    IOSimpleLockUnlockEnableInterrupt(lock, state);
    return result;
}

extern "C" bool t733_bt_signal(t733::bluetooth::Signal action)
{
    using t733::bluetooth::Signal;
    if (!ready(86) || !t733_radio_owned()) return false;
    if (action != Signal::PowerDown && action != Signal::Disconnect &&
        (t733_radio_requested() || !t733_wlan_runtime_open())) return false;
    auto &pad = btreset::reset;
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    bool result = false;
    switch (action) {
        case Signal::PowerUp: result = pad.raise(); break;
        case Signal::Powered: result = pad.powered(false); break;
        case Signal::Connect: result = pad.route(true); break;
        case Signal::Connected: result = pad.powered(true); break;
        case Signal::Disconnect: result = pad.route(false); break;
        case Signal::PowerDown: result = pad.lower(); break;
    }
    IOSimpleLockUnlockEnableInterrupt(lock, state);
    return result;
}

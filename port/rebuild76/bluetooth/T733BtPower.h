// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included next to T733BtRails.h by the only owner of DRV2 TCS1.
#pragma once

namespace t733::bluetooth::supply {

struct IoSupply {
    unsigned reply[2] = {}, touched = 0, confirmed = 0, dropped = 0, tagged = 0;
    unsigned sameAck = 0, nonzeroAck = 0;
    unsigned writes = 0, checks = 0, failed = 0, step = 0;
    int rc = 0, undo = 0;
    bool held = false, powered = false, released = false;
    unsigned width = 3;

    static bool running()
    {
        return t733_radio_owned() && !t733_radio_requested() && t733_wlan_runtime_open() &&
               !get_system_inshutdown() && t733_bt_reset_low(2);
    }

    // Each target operation follows an independent, nonzero reference
    // in the same slot. If a stop intervened after a reference, first
    // read the other reference so that the next reply must transition.
    template<class IO> int reference(IO &io, unsigned index, bool cleanup, bool verify)
    {
        unsigned &previous = reply[verify];
        const auto direction = verify ? Direction::Verify : Direction::Prime;
        const unsigned expected = index >= 6 ? penWord : equal::value[2];
        if (previous == expected) {
            const int other = readOne(io, index >= 6 ? 0 : 6, true, previous, cleanup, direction);
            if (other) return other;
        }
        return readOne(io, index, true, previous, cleanup, direction);
    }

    template<class IO> int set(IO &io, unsigned field, bool cleanup)
    {
        if (field >= width || field >= fieldCount || (!cleanup && !running())) return -16;
        const unsigned index = fields[field], bit = 1u << field;
        const unsigned value = cleanup ? 0 : requested[field];
        int err = reference(io, index, cleanup, false);
        if (err) return err;
        bool sent = false;
        const unsigned before = reply[0];
        err = transfer(io, index, false, reply[0], cleanup ? Direction::Drop : Direction::Raise,
                       value, cleanup, sent);
        if (sent) {
            ++writes;
            if (!cleanup) touched |= bit;
        }
        if (err && !(sent && err == -11 && idle(io))) return err;
        const int status = err;
        const unsigned mask = bit << (cleanup ? width : 0);
        if (reply[0] == before) sameAck |= mask;
        if (reply[0]) nonzeroAck |= mask;
        // Even if shutdown just began, account for the completed write
        // before lowering any earlier request. No write is retried.
        err = reference(io, index, true, true);
        if (!err) err = readOne(io, index, false, reply[1], true, Direction::Verify);
        if (err) return err;
        ++checks;
        if (reply[1] >> 31) tagged |= mask;
        if ((reply[1] & 0x7fffffffu) != value) return -84;
        if (cleanup) dropped |= bit;
        else {
            if (width == fieldCount && !(tagged & mask)) return -84;
            confirmed |= bit;
        }
        return status;
    }

    template<class IO> int acquire(IO &io)
    {
        step = 1;
        if (!idle(io) || t733_radio_requested() || get_system_inshutdown() ||
            !t733_bt_se7_isolated() || !t733_bt_reset_low(1)) return -16;
        IOSleep(50);
        held = running();
        if (!held) return -11;
        for (unsigned i = 0; i < 3; ++i) {
            step = 2 + i;
            const int err = set(io, i, false);
            if (err) return err;
        }
        step = 5;
        IOSleep(10);
        powered = confirmed == 7 && running() && idle(io);
        return powered ? 0 : -11;
    }

    template<class IO> bool execute(IO &io, bool serial, bool baseline)
    {
        if (serial && baseline) rc = acquire(io);
        else rc = -6;
        // Stop at a failed disable. Do not lower mode or voltage on an
        // enabled or unconfirmed supply. Preserve the original error.
        for (unsigned i = 3; i > 0; --i) {
            if (!(touched & (1u << (i - 1)))) continue;
            const int err = set(io, i - 1, true);
            if (err && !undo) { failed = i; undo = err; }
            if (!(dropped & (1u << (i - 1)))) break;
        }
        released = dropped == touched && (!step || t733_bt_reset_low(0));
        const bool quiet = idle(io);
        const bool isolated = t733_bt_se7_isolated();
        if (!rc && (undo || !released || !quiet || !isolated)) rc = -5;
        printf("T733 BTIO: rc=%d step=%u serial=%u baseline=%u low=%u on=%u undo=%d failed=%u released=%u idle=%u pins=%u\n",
               rc, step, unsigned(serial), unsigned(baseline), unsigned(held), unsigned(powered),
               undo, failed, unsigned(released), unsigned(quiet), unsigned(isolated));
        printf("T733 BTIO: touched=%x confirmed=%x dropped=%x tagged=%x writes=%u checks=%u same=%x nonzero=%x\n",
               touched, confirmed, dropped, tagged, writes, checks, sameAck, nonzeroAck);
        // The kernel handoff is independent of the diagnostic outcome.
        return released && (!touched || quiet);
    }
};
// Only the serving worker advances this sequence. Keep the reference
// rail up and pump GLINK during the mandatory reset and discharge times.
struct VersionSupply : IoSupply {
    enum class Phase { Inactive, Low, Boot, Exchange, Discharge, Done };
    Phase phase = Phase::Inactive;
    unsigned failedMask = 0;
    bool serial = false, baseline = false, high = false, tried = false;
    bool portReleased = true, down = false, quiet = false, isolated = false;
    uint64_t deadline = 0;

    bool pending() const { return phase != Phase::Inactive && phase != Phase::Done; }
    bool safe() const { return phase == Phase::Done && released && portReleased && quiet; }

    template<class IO> void finish(IO &io)
    {
        // A failed disable vetoes the rest of that regulator's release.
        // Independently undo all other requests that reached the trigger.
        constexpr unsigned group[] = {7, 7, 7, 0x38, 0x38, 0x38, 0xc0, 0xc0};
        static_assert(sizeof(group) / sizeof(group[0]) == fieldCount);
        unsigned blocked = 0;
        for (unsigned i = fieldCount; i > 0; --i) {
            const unsigned bit = 1u << (i - 1);
            if (!(touched & bit) || (blocked & bit)) continue;
            const int err = set(io, i - 1, true);
            if (err) {
                failedMask |= bit;
                if (!undo) undo = err;
            }
            if (!(dropped & bit)) blocked |= group[i - 1];
        }
        released = dropped == touched && (!step || t733_bt_reset_low(0));
        quiet = idle(io);
        isolated = t733_bt_se7_isolated();
        if (!rc && (!released || !quiet || !isolated || undo || !portReleased || !down)) rc = -5;
        phase = Phase::Done;
        printf("T733 BTPWR: rc=%d step=%u serial=%u baseline=%u low=%u on=%u high=%u tried=%u down=%u\n",
               rc, step, unsigned(serial), unsigned(baseline), unsigned(held), unsigned(powered),
               unsigned(high), unsigned(tried), unsigned(down));
        printf("T733 BTPWR: touched=%x confirmed=%x dropped=%x tagged=%x writes=%u checks=%u same=%x nonzero=%x\n",
               touched, confirmed, dropped, tagged, writes, checks, sameAck, nonzeroAck);
        printf("T733 BTPWR: undo=%d failed=%x port=%u released=%u idle=%u pins=%u safe=%u\n",
               undo, failedMask, unsigned(portReleased), unsigned(released), unsigned(quiet),
               unsigned(isolated), unsigned(safe()));
    }

    template<class IO> void start(IO &io, bool loopOk, bool votesOk)
    {
        if (phase != Phase::Inactive) return;
        width = fieldCount;
        serial = loopOk;
        baseline = votesOk;
        if (!serial || !baseline) { rc = -6; finish(io); return; }
        step = 1;
        if (!idle(io) || t733_radio_requested() || get_system_inshutdown() ||
            !t733_bt_se7_isolated() || !t733_bt_reset_low(1) || !running()) {
            rc = -16;
            finish(io);
            return;
        }
        held = true;
        for (unsigned i = 0; i < fieldCount; ++i) {
            step = 2 + i;
            rc = set(io, i, false);
            if (rc) { finish(io); return; }
        }
        // btpower.c holds BT_EN low for 50 ms after regulator setup.
        step = 10;
        phase = Phase::Low;
        deadline = lx_os_nanoseconds() + 50000000ULL;
    }

    void shutdown()
    {
        if (!t733_bt_signal(Signal::PowerDown) && !rc) rc = -5;
        phase = Phase::Discharge;
        deadline = lx_os_nanoseconds() + 100000000ULL;
    }

    template<class IO> void advance(IO &io, bool serving)
    {
        if (!pending()) return;
        const bool stop = !serving || t733_radio_requested() || get_system_inshutdown() ||
                          !t733_wlan_runtime_open() || !idle(io);
        if (phase == Phase::Discharge) {
            if (lx_os_nanoseconds() < deadline) return;
            down = t733_bt_reset_low(3);
            finish(io);
            return;
        }
        const uint64_t now = lx_os_nanoseconds();
        if (phase == Phase::Exchange) {
            // The port owns the mapping until the terminal reply. This
            // includes an interrupted service loop and an early drain.
            const auto state = t733_bt_hci_poll(now, stop);
            if (state == PortState::Pending) return;
            portReleased = state == PortState::Released;
            if (stop) rc = -11;
            shutdown();
            return;
        }
        if (!stop && now < deadline) return;
        if (phase == Phase::Low) {
            powered = !stop && confirmed == 0xff && tagged == 0xff && running();
            if (!powered) { rc = -11; finish(io); return; }
            step = 11;
            if (!t733_bt_signal(Signal::PowerUp)) { rc = -5; shutdown(); return; }
            phase = Phase::Boot;
            deadline = lx_os_nanoseconds() + 50000000ULL;
            return;
        }
        step = 12;
        high = !stop && t733_bt_signal(Signal::Powered);
        if (!high) rc = -11;
        else {
            step = 13;
            tried = true;
            const auto state = t733_bt_hci_version(now);
            portReleased = state == PortState::Released;
            if (state == PortState::Pending) {
                phase = Phase::Exchange;
                return;
            }
        }
        shutdown();
    }

    template<class IO> void drain(IO &io)
    {
        // An early exit of serve() cannot bypass cleanup. Never reassert
        // BT_EN or retry a command here. No wait in the normal stop path.
        if (!pending()) return;
        advance(io, false);
        if (phase != Phase::Discharge) return;
        const uint64_t now = lx_os_nanoseconds();
        if (now < deadline) IOSleep(unsigned((deadline - now + 999999ULL) / 1000000ULL));
        down = t733_bt_reset_low(3);
        finish(io);
    }
};
} // namespace t733::bluetooth::supply

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included inside se7. The internal route is established and checked
// before either sequencer starts. No external TX, RX, CTS or RFR path.
namespace fifo {
constexpr unsigned mCmd = 0x600, mCtrl = 0x604, mIrq = 0x610, mAck = 0x618;
constexpr unsigned sCmd = 0x630, sCtrl = 0x634, sIrq = 0x640, sAck = 0x648;
constexpr unsigned tx = 0x700, rx = 0x780, txStatus = 0x800, rxStatus = 0x804;
constexpr unsigned irqRoute = 0xe1c, loop = 0x22c, txLength = 0x270, rxThreshold = 0x810;
constexpr unsigned status = 0x40, mActive = 1, sActive = 1u << 12, start = 1u << 27;
constexpr unsigned rxMask = 0x1ffffff, txMask = 0xfffffff, last = 1u << 31;
constexpr unsigned commandError = 0x3e, fifoError = 0x33000000, serialError = 0x3e00;
// H4 command framing, Qualcomm version request. The internal path must
// return the exact five octets, including a one-byte final FIFO word.
constexpr uint8_t versionRequest[] = {1, 0, 0xfc, 1, 0x19};
constexpr unsigned size = sizeof(versionRequest);
constexpr Setting route[] = {
    {irqRoute, 12, 0},      // only the SE7 M/S routes, never the GIC
};
constexpr Setting local[] = {
    {loop, 3, 3},           // both data and hardware flow control
    {rxThreshold, 63, 16},  // 32-word receive FIFO
    {txLength, 0xffffff, size}
};

struct Transfer {
    Settings<1> routing;
    Settings<3> fields;
    uint32_t step, sent, received, txEvents, rxEvents, count, tail, canceled, aborted;
    uint32_t output, gating, select;
    int rc;
    bool matched, idle, restored, isolated;

    bool connected(uintptr_t se) const
    {
        return routing.matches(se, route, true) && fields.matches(se, local, true) &&
               (read32(se, irqRoute) & 15) == 3 &&
               !(read32(se, 0xe18) & 15) && !(read32(se, 0x258) & 1) &&
               (read32(se, master) & dividerMask) == run &&
               (read32(se, slave) & dividerMask) == run && t733_bt_se7_isolated();
    }

    bool healthy(uintptr_t se)
    {
        txEvents |= read32(se, mIrq);
        rxEvents |= read32(se, sIrq);
        return !(txEvents & (commandError | fifoError)) &&
               !(rxEvents & (commandError | 0x03000000 | serialError)) && !touchStop.stopping();
    }

    bool wait(uintptr_t se, uint32_t mask, uint32_t wanted)
    {
        for (unsigned i = 0; i <= 250; ++i) {
            if ((read32(se, status) & mask) == wanted) return true;
            if (i < 250) IODelay(2);
        }
        return false;
    }

    int exchange(uintptr_t se)
    {
        step = 1;
        if (!routing.apply(se, route, true) || !fields.apply(se, local, true) ||
            !connected(se) || !healthy(se) ||
            (read32(se, status) & (sActive | mActive))) return -16;
        step = 2;
        write32(se, sCmd, start);
        if (!wait(se, mActive | sActive, sActive) || !healthy(se) || !connected(se) ||
            (read32(se, rxStatus) & rxMask)) return -6;
        step = 3;
        write32(se, mCmd, start);
        if (!wait(se, mActive | sActive, mActive | sActive) || !healthy(se) ||
            !connected(se) || (read32(se, txStatus) & txMask)) return -5;
        step = 4;
        for (unsigned pos = 0; pos < size; pos += 4) {
            if ((read32(se, status) & (sActive | mActive)) != (sActive | mActive) ||
                (read32(se, txStatus) & txMask) >= 16) return -5;
            uint32_t word = 0;
            for (unsigned i = 0; i < 4 && pos + i < size; ++i) {
                word |= uint32_t(versionRequest[pos + i]) << (i * 8);
                ++sent;
            }
            write32(se, tx, word);
        }
        // Five 8N1 characters plus the 160-bit idle timeout take about
        // 1.83 ms at 115200. Read only the completed, bounded FIFO group.
        step = 5;
        for (unsigned i = 0; i <= 1500; ++i) {
            if (!healthy(se)) return -5;
            uint32_t value = read32(se, rxStatus);
            count = value & rxMask;
            tail = (value >> 28) & 7;
            if (count > 2) return -84;
            if ((txEvents & 1) && (value & last) && count) {
                if (!connected(se) || (read32(se, status) & mActive) ||
                    (read32(se, txStatus) & txMask) || count != 2 || tail != 1) return -84;
                step = 6;
                bool same = true;
                for (unsigned j = 0; j < count; ++j) {
                    if ((read32(se, rxStatus) & rxMask) != count - j) return -84;
                    const uint32_t data = read32(se, rx);
                    for (unsigned k = 0; k < 4 && received < size; ++k) {
                        if (uint8_t(data >> (8 * k)) != versionRequest[received]) same = false;
                        ++received;
                    }
                }
                if (!same || received != size || !healthy(se) ||
                    (read32(se, rxStatus) & rxMask)) return -84;
                matched = true;
                step = 7;
                return 0;
            }
            if (i < 1500) IODelay(4);
        }
        return -60;
    }

    // No retries. Cancel only a command started here. An unresponsive
    // sequencer can be aborted locally without resetting the wrapper.
    bool stop(uintptr_t se, unsigned reg, unsigned active, unsigned bit)
    {
        if (!(read32(se, status) & active)) return true;
        canceled |= bit;
        write32(se, reg, 4);
        if (wait(se, active, 0)) return true;
        aborted |= bit;
        write32(se, reg, 2);
        return wait(se, active, 0);
    }

    bool finish(uintptr_t se)
    {
        if (step >= 2) {
            const bool offM = step < 3 || stop(se, mCtrl, mActive, 1);
            const bool offS = stop(se, sCtrl, sActive, 2);
            if (!offM || !offS || (read32(se, status) & (mActive | sActive))) return false;
            // Flush only a residual response from our own isolated RX.
            unsigned pending = read32(se, rxStatus) & rxMask;
            if (pending > 32) return false;
            for (unsigned i = 0; i < pending && (read32(se, rxStatus) & rxMask); ++i)
                (void)read32(se, rx);
        }
        // Releasing the CTS/RFR loop can itself latch an IO edge. Keep
        // the routes masked until both the loop and those events are gone.
        if (read32(se, status) & (mActive | sActive)) return false;
        const bool reset = fields.apply(se, local, false, true);
        if (routing.written && routing.matches(se, route, true)) {
            for (unsigned i = 0; i < 4; ++i) {
                IODelay(2);
                const uint32_t s = read32(se, sIrq);
                const uint32_t m = read32(se, mIrq);
                if (!(s | m)) break;
                rxEvents |= s;
                txEvents |= m;
                if (s) write32(se, sAck, s);
                if (m) write32(se, mAck, m);
            }
            if (read32(se, sIrq) || read32(se, mIrq)) return false;
        }
        // Return interrupt routing last.
        return routing.apply(se, route, false) && reset;
    }

    void execute(uintptr_t se)
    {
        output = read32(se, 0x24) & 0x7f;
        gating = read32(se, 0x28) & 0x37f;
        select = read32(se, 0x240) & 0xffff;
        if (!t733_bt_se7_isolated() || !quiet(se) || !staticFormat(se) || touchStop.stopping() ||
            ((read32(se, mCtrl) | read32(se, sCtrl)) & 7) ||
            !routing.snapshot(se, route) || !fields.snapshot(se, local)) {
            rc = -16;
        } else {
            rc = exchange(se);
            restored = finish(se);
            if (!restored || aborted) rc = -5;
        }
        idle = quiet(se);
        isolated = t733_bt_se7_isolated();
        if (!rc && (!idle || !isolated)) rc = -11;
    }

    void report() const
    {
        printf("T733 FIFO7: rc=%d step=%u tx=%u rx=%u words=%u tail=%u match=%u idle=%u restored=%u pins=%u\n",
               rc, step, sent, received, count, tail, unsigned(matched), unsigned(idle),
               unsigned(restored), unsigned(isolated));
        printf("T733 FIFO7: irq=%x/%x cancel=%x abort=%x changes=%x output=%x gating=%x select=%x\n",
               txEvents, rxEvents, canceled, aborted, routing.written | (fields.written << 1),
               output, gating, select);
    }
};
} // namespace fifo

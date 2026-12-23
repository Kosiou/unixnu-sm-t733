// SPDX-License-Identifier: BSD-2-Clause-Patent
// Inside se7. Version, capability reads and optional controller-local
// startup. No controller download, address access, RF setup or pairing.
namespace hci {
using t733::bluetooth::Signal;
constexpr Setting externalFields[] = {
    {fifo::rxThreshold, 63, 16}, {fifo::txLength, 0xffffff, fifo::size}
};
constexpr Setting queryLength[] = {{fifo::txLength, 0xffffff, 4}};
constexpr Setting queryFields[] = {externalFields[0], queryLength[0]};

struct Port {
    fifo::Transfer wire;
    Settings<2> config;
    Version version;
    Capabilities caps;
    Settings<1> reframe;
    uint32_t stage, groups, words, discard;
    bool cts, detached, restored, empty, started, extended, shortRequest;

    bool connected(uintptr_t se) const
    {
        return wire.routing.matches(se, fifo::route, true) &&
               config.matches(se, shortRequest ? queryFields : externalFields, true) &&
               (read32(se, fifo::irqRoute) & 15) == 3 &&
               !((read32(se, fifo::loop) & 3) | (read32(se, 0x25c) & 3) |
                 (read32(se, 0x2ac) & 0x80000003) | (read32(se, 0xe18) & 15) |
                 (read32(se, 0x258) & 1)) &&
               (read32(se, master) & dividerMask) == run &&
               (read32(se, slave) & dividerMask) == run &&
               t733_bt_signal(Signal::Connected);
    }

    // Only the WLAN service loop enters this object. No register access
    // or clock lease crosses threads. A positive value yields to GLINK.
    static constexpr int more = 1;
    static constexpr uint64_t ms = 1000000ULL;
    Reply reply;
    uint64_t began, lastPoll, readyAt, deadline, prepared;
    unsigned polls, waits, throttled, idlePolls, longest, paused[2], pauses;
    unsigned replyWords;
    bool spaced, canceled;

    template<class Event>
    int receive(uintptr_t se, Event &event, unsigned &groupCount, unsigned &wordCount)
    {
        using namespace fifo;
        if (!wire.healthy(se) || !connected(se) || !(read32(se, status) & sActive)) return -5;
        const uint32_t state = read32(se, rxStatus);
        const unsigned count = state & rxMask;
        const unsigned tail = (state >> 28) & 7;
        if (count > 32 || wordCount + count > 32) return -84;
        // Never consume a partially packed final word before RX_LAST.
        // Preserve the parser and the per-command budget across groups.
        if ((state & last) && count) {
            if (tail > 4) return -84;
            const unsigned bytes = (count - 1) * 4 + (tail ? tail : 4);
            if (event.consumed + bytes > Event::length) return -84;
            ++groupCount;
            for (unsigned j = 0; j < count; ++j) {
                if ((read32(se, rxStatus) & rxMask) != count - j) return -84;
                const uint32_t data = read32(se, rx);
                ++wordCount;
                for (unsigned k = 0; k < 4 && j * 4 + k < bytes; ++k)
                    if (!event.accept(uint8_t(data >> (8 * k)))) return -84;
            }
            if (read32(se, sIrq) & (1u << 27)) write32(se, sAck, 1u << 27);
        }
        if (!event.complete() || !(read32(se, mIrq) & 1)) { ++waits; return more; }
        if ((read32(se, status) & mActive) || (read32(se, txStatus) & txMask) ||
            (read32(se, rxStatus) & rxMask) || !wire.healthy(se)) return -84;
        return 0;
    }

    int prepare(unsigned index, uint64_t now)
    {
        while (index < caps.limit && !caps.allowed(index)) caps.skipped |= 1u << index++;
        if (index >= caps.limit) return 0;
        caps.step = index + 1;
        caps.op = queries[index].op;
        if (index && !caps.credit) return -11;
        // Leave the secondary sequencer running. The two post-reset
        // reads are deliberately separated in mode 10. Never reissue
        // a transaction, even when CTS or a completion times out.
        prepared = now;
        readyAt = now;
        if (spaced && (caps.op == 0x0c19 || caps.op == 0x0c6c)) readyAt += 1000 * ms;
        deadline = readyAt + 150 * ms;
        return more;
    }

    int capabilities(uintptr_t se, uint64_t now)
    {
        using namespace fifo;
        caps.attempted = true;
        if (!version.complete() || version.product != 0x15 || version.rom != 0x101 ||
            version.soc != 0x40140110 || version.patch != 0x24c7) return -34;
        if (!connected(se) || !wire.healthy(se) ||
            (read32(se, status) & (mActive | sActive)) != sActive ||
            !reframe.snapshot(se, queryLength) ||
            (reframe.saved[0] & 0xffffff) != fifo::size ||
            !reframe.apply(se, queryLength, true)) return -16;
        shortRequest = true;
        return prepare(0, now);
    }

    int command(uintptr_t se, uint64_t now)
    {
        using namespace fifo;
        const unsigned i = caps.step - 1, bit = 1u << i;
        if (caps.sent & bit) {
            const unsigned before = reply.consumed, previousWords = replyWords;
            int result = receive(se, reply, caps.groups, replyWords);
            caps.words += replyWords - previousWords;
            caps.received += reply.consumed - before;
            caps.parse = reply.error;
            if (result) return result;
            result = caps.record(reply);
            if (result) return result;
            caps.done |= bit;
            return prepare(i + 1, now);
        }
        if (!connected(se) || !wire.healthy(se) ||
            (read32(se, status) & (mActive | sActive)) != sActive ||
            (read32(se, txStatus) & txMask) || (read32(se, rxStatus) & rxMask) ||
            !(read32(se, mIrq) & 1)) return -16;
        if (now < readyAt) { ++idlePolls; return more; }
        if (read32(se, 0x908) & 2u) { ++throttled; return more; }
        // Switch between the snapshotted 5-byte vendor framing and
        // 4-byte reads only at a proven TX boundary. Keep RX armed.
        const bool page = caps.op == 0x1004;
        if (page && (i < startupCount || i - startupCount > 2)) return -22;
        if (shortRequest == page) {
            if (!reframe.apply(se, queryLength, !page)) return -5;
            shortRequest = !page;
            if (!connected(se) || !wire.healthy(se)) return -5;
        }
        // Acknowledge the previous completion only when the new command
        // can be submitted. Its own completion must be a distinct edge.
        write32(se, mAck, 1);
        if ((read32(se, mIrq) & 1) || !connected(se) || (read32(se, rxStatus) & rxMask) ||
            (read32(se, status) & (sActive | mActive)) != sActive) return -16;
        write32(se, mCmd, start);
        if (!wire.wait(se, mActive | sActive, mActive | sActive) ||
            !wire.healthy(se) || !connected(se) || (read32(se, mIrq) & 1) ||
            (read32(se, txStatus) & txMask) || (read32(se, rxStatus) & rxMask)) return -5;
        caps.kind = caps.credit = caps.result = 0;
        reply = {};
        replyWords = 0;
        reply.spec = queries[i];
        write32(se, tx, 1u | (queries[i].op << 8) | (unsigned(page) << 24));
        caps.sent |= bit;
        caps.transmitted += 4;
        if (page) {
            if ((read32(se, status) & (sActive | mActive)) != (sActive | mActive) ||
                (read32(se, txStatus) & txMask) >= 16) return -5;
            write32(se, tx, i - startupCount);
            ++caps.transmitted;
        }
        if (readyAt != prepared) {
            pauses |= bit;
            paused[caps.op == 0x0c6c] = unsigned((now - prepared) / ms);
        }
        deadline = now + 150 * ms;
        return more;
    }

    int open(uintptr_t se, uint64_t now)
    {
        using namespace fifo;
        began = lastPoll = now;
        if (!quiet(se) || !staticFormat(se) || touchStop.stopping() ||
            ((read32(se, mCtrl) | read32(se, sCtrl)) & 7) ||
            (read32(se, 0x24) & 0x7f) != 0x7f || (read32(se, 0x28) & 0x37f) != 0x7f ||
            (read32(se, 0x240) & 0xffff) != 0x31c ||
            !wire.routing.snapshot(se, route) || !config.snapshot(se, externalFields)) return -16;
        started = true;
        stage = 1;
        if (!wire.routing.apply(se, route, true) || !config.apply(se, externalFields, true) ||
            (read32(se, loop) & 3) || !wire.healthy(se) ||
            (read32(se, status) & (mActive | sActive))) return -16;
        stage = 2;
        if (!t733_bt_signal(Signal::Connect) || !connected(se)) return -16;
        stage = 3;
        write32(se, sCmd, start);
        if (!wire.wait(se, mActive | sActive, sActive) || !wire.healthy(se)) return -6;
        stage = 4;
        deadline = now + 100 * ms;
        return more;
    }

    int sendVersion(uintptr_t se, uint64_t now)
    {
        using namespace fifo;
        if (!connected(se) || !wire.healthy(se) || (read32(se, rxStatus) & rxMask)) return -5;
        if (read32(se, 0x908) & 2u) { ++throttled; return more; }
        IODelay(20);
        if (read32(se, 0x908) & 2u) { ++throttled; return more; }
        cts = true;
        if ((read32(se, status) & (mActive | sActive)) != sActive ||
            (read32(se, txStatus) & txMask) || !connected(se)) return -16;
        stage = 5;
        write32(se, mCmd, start);
        if (!wire.wait(se, mActive | sActive, mActive | sActive) ||
            !wire.healthy(se) || !connected(se) || (read32(se, rxStatus) & rxMask)) return -5;
        for (unsigned pos = 0; pos < fifo::size; pos += 4) {
            if ((read32(se, status) & (sActive | mActive)) != (sActive | mActive) ||
                (read32(se, txStatus) & txMask) >= 16) return -5;
            uint32_t word = 0;
            for (unsigned i = 0; i < 4 && pos + i < fifo::size; ++i) {
                word |= uint32_t(versionRequest[pos + i]) << (i * 8);
                ++wire.sent;
            }
            write32(se, tx, word);
        }
        stage = 6;
        deadline = now + 150 * ms;
        return more;
    }

    int poll(uintptr_t se, uint64_t now, bool stop, bool clocked)
    {
        ++polls;
        if (now < lastPoll) return -60;
        const unsigned gap = unsigned((now - lastPoll) / ms);
        if (gap > longest) longest = gap;
        lastPoll = now;
        if (stop) { canceled = true; return -11; }
        if (!clocked) return -5;
        if (now > deadline || now - began > 6000 * ms) return -60;
        if (stage == 4) return sendVersion(se, now);
        if (stage == 6) {
            const int err = receive(se, version, groups, words);
            if (err) return err;
            stage = 7;
            return extended ? capabilities(se, now) : 0;
        }
        return command(se, now);
    }

    bool finish(uintptr_t se)
    {
        using namespace fifo;
        const bool offM = stage < 5 || wire.stop(se, mCtrl, mActive, 1);
        const bool offS = stage < 3 || wire.stop(se, sCtrl, sActive, 2);
        detached = stage < 2 || t733_bt_signal(Signal::Disconnect);
        if (!offM || !offS || (read32(se, status) & (mActive | sActive))) return false;
        if (stage >= 3) {
            while (discard < 32 && (read32(se, rxStatus) & rxMask)) {
                (void)read32(se, rx);
                ++discard;
            }
        }
        const bool reverted = !reframe.written || reframe.apply(se, queryLength, false);
        const bool reset = config.apply(se, externalFields, false, true);
        if (wire.routing.written && wire.routing.matches(se, route, true)) {
            // The initial snapshot was idle. CTS changes during routing
            // can latch edges. Acknowledge only observed SE7 M/S causes.
            for (unsigned i = 0; i < 4; ++i) {
                IODelay(2);
                const uint32_t s = read32(se, sIrq), m = read32(se, mIrq);
                if (!(s | m)) break;
                wire.rxEvents |= s;
                wire.txEvents |= m;
                if (s) write32(se, sAck, s);
                if (m) write32(se, mAck, m);
            }
            if (read32(se, sIrq) || read32(se, mIrq)) return false;
        }
        return detached && wire.routing.apply(se, route, false) && reset && reverted;
    }

    void report(int result, unsigned check, bool setup, bool reset, bool gate) const
    {
        printf("T733 HCI: rc=%d check=%u setup=%u start=%u step=%u cts=%u tx=%u rx=%u parse=%u\n",
               result, check, unsigned(setup), unsigned(started), stage, unsigned(cts),
               wire.sent, version.consumed, version.error);
        printf("T733 HCI: groups=%u words=%u discard=%u irq=%x/%x cancel=%x abort=%x\n",
               groups, words, discard, wire.txEvents, wire.rxEvents, wire.canceled, wire.aborted);
        printf("T733 HCI: detached=%u restored=%u empty=%u clock=%u gate=%u\n",
               unsigned(detached), unsigned(restored), unsigned(empty), unsigned(reset), unsigned(gate));
        if (!result && version.complete())
            printf("T733 HCI: product=%x patch=%x rom=%x soc=%x\n",
                   version.product, version.patch, version.rom, version.soc);
        if (caps.attempted) caps.report();
        if (spaced && started)
            printf("T733 BTPOLL: polls=%u idle=%u rxwait=%u ctswait=%u maxgap=%u elapsed=%u paused=%x scan=%u host=%u stop=%u\n",
                   polls, idlePolls, waits, throttled, longest, unsigned((lastPoll - began) / ms),
                   pauses, paused[0], paused[1], unsigned(canceled));
    }
};
} // namespace hci

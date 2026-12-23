// SPDX-License-Identifier: BSD-2-Clause-Patent
// Bounded in-band requests on QUAT RX_0. No clock, port start, TX or mapping.
#pragma once
#include "AprReply.h"

namespace t733::audio {
struct AprPort {
    static constexpr unsigned getState = 0x1290c, stateReply = 0x1290d;
    static constexpr unsigned getV2 = 0x100f0, replyV2 = 0x10106;
    static constexpr unsigned setV3 = 0x100fa, getV3 = 0x100fb, replyV3 = 0x10108;
    static constexpr unsigned portId = 0x9030, portIndex = 103;
    static constexpr unsigned module = 0x1020c, parameter = 0x1029d;
    // Samsung QUAT RX defaults with the board's S24_LE stereo override.
    // TDM version, channels, rate, bits, PCM/short sync, internal/slots,
    // output control/inversion, data delay/slot width, active slot mask.
    static constexpr uint32_t format[] = {1, 2, 48000, 24, 0, 1 | (8u << 16),
                                          0, 1 | (32u << 16), 3};
    static constexpr unsigned dataBytes = sizeof(format), packed = 16 + dataBytes;
    static constexpr unsigned setupBytes = 20 + 20 + packed;
    static_assert(dataBytes == 36 && setupBytes == 92);

    struct Transaction : AprReply {
        unsigned ack = 0, reuse = 0, received = 0;
        void timeout(unsigned now)
        {
            if (start && !end && now - start >= 1300) { rc = -10; end = now; }
        }
    };
    Transaction ready {}, setup {}, tdm {};
    bool enabled = false, v3 = false, configure = false;
    unsigned paramHeader = 0, readback = 0;
    unsigned queryBytes() const { return v3 ? 52 : 56; }
    unsigned maxBytes() const { return configure ? setupBytes : queryBytes(); }
    unsigned running = 0, channels = 0, rate = 0, width = 0, slots = 0, slotWidth = 0;
    unsigned activeSlots = 0, internal = 0, sync = 0, delay = 0;

    Transaction &current() { return tdm.start ? tdm : (setup.start ? setup : ready); }

    bool acknowledge(bool reusable)
    {
        auto &r = current();
        if (!r.start || r.ack) return false;
        r.ack = 1;
        r.reuse = unsigned(reusable);
        return true;
    }

    // Require a correlated response and RX_DONE_W_REUSE at each step.
    // Never retry a rejected or unacknowledged parameter change.
    unsigned due(unsigned now) const
    {
        if (!enabled || now < 6100 || now >= 9600) return 0;
        if (!ready.start) return AprReply::bytes;
        if (tdm.start || !ready.complete || !ready.reuse || !running ||
            now - ready.end < 200) return 0;
        if (configure) {
            if (!v3) return 0;
            if (!setup.start) return setupBytes;
            if (!setup.complete || !setup.reuse || now - setup.end < 200) return 0;
        }
        return queryBytes();
    }

    template<class Reply> bool send(Reply &out, unsigned n, unsigned now)
    {
        if (!n || n != due(now)) return false;
        if (n == AprReply::bytes) {
            out.put((n << 16) | 0x250, 0x503);
            out.put(0x403, 0);
            out.put(getState, 0);
            ready.start = now;
        } else if (n == setupBytes) {
            out.put((n << 16) | 0x250, 0x504);
            out.put(0x404, portIndex);
            out.put(setV3, portId);
            out.put(0, 0);
            out.put(0, packed); // no shared memory, size includes parameter header
            out.put(module, 0); // instance and reserved fields
            out.put(parameter, dataBytes);
            for (unsigned i = 0; i < 8; i += 2) out.put(format[i], format[i+1]);
            out.put(format[8], 0); // GLINK alignment outside APR length
            setup.start = now;
        } else {
            out.put((n << 16) | 0x250, 0x504);
            out.put(0x404, portIndex);
            out.put(v3 ? getV3 : getV2, portId | (v3 ? 0u : (12u + dataBytes) << 16));
            out.put(0, 0); // no address
            out.put(0, module); // no mapping handle
            if (v3) {
                out.put(0, parameter); // instance 0 and reserved halfword 0
                out.put(dataBytes, 0); // GLINK padding outside the APR packet
            } else {
                out.put(parameter, module);
                out.put(parameter, dataBytes);
            }
            tdm.start = now;
        }
        return true;
    }

    int parseTdm(const uint32_t *data, unsigned size)
    {
        if (size < 4) return -20;
        tdm.status = data[0];
        const unsigned words = v3 ? 5 : 4;
        // On failure retain only comparison bits for the envelope. Do not
        // treat any trailing bytes as the effective hardware configuration.
        if (size >= words*4) {
            paramHeader = unsigned(data[1] == module) |
                          unsigned(!v3 || data[2] == 0) << 1 |
                          unsigned(data[words-2] == parameter) << 2 |
                          unsigned(data[words-1] == dataBytes) << 3 |
                          unsigned(size == words*4 + dataBytes) << 4;
        }
        if (tdm.status) return -21;
        if (paramHeader != 31 || data[words] != 1) return -22;
        const auto *v = data + words;
        const unsigned count = v[1], hz = v[2], bits = v[3];
        const unsigned num = v[5] >> 16, slot = v[7] >> 16, mask = v[8];
        if (!count || count > 8 || hz < 8000 || hz > 384000 ||
            (bits != 16 && bits != 24) || (v[4] & 65535) || (v[4] >> 16) > 2 ||
            (v[5] & 65535) > 1 || !num || num > 32 ||
            (v[6] & 65535) > 1 || (v[6] >> 16) > 1 || (v[7] & 65535) > 2 ||
            (slot != 16 && slot != 24 && slot != 32) || slot < bits ||
            !mask || (num < 32 && (mask >> num))) return -23;
        unsigned used = 0;
        for (unsigned m = mask; m; m &= m-1) ++used;
        if (used != count) return -24;
        channels = count;
        rate = hz;
        width = bits;
        slots = num;
        slotWidth = slot;
        activeSlots = mask;
        internal = v[5] & 65535;
        sync = v[4] >> 16;
        delay = v[7] & 65535;
        if (configure)
            for (unsigned i = 0; i < dataBytes/4; ++i)
                if (v[i] == format[i]) readback |= 1u << i;
        return 0;
    }

    void receive(const uint32_t *p, unsigned n, unsigned now)
    {
        auto &r = current();
        ++r.received;
        if (!r.start || r.rc || r.complete) return;
        int result;
        if (&r == &ready) result = r.prefix(p, n, 3, 0, getState, stateReply, true);
        else if (&r == &setup) result = r.prefix(p, n, 4, portIndex, setV3, AprReply::basicReply);
        else result = r.prefix(p, n, 4, portIndex, v3 ? getV3 : getV2, v3 ? replyV3 : replyV2);
        if (!result) return;
        if (result == 1) {
            const auto *data = p + r.header/4;
            const unsigned size = n - r.header;
            if (&r == &setup) result = 0; // exact opcode and zero status checked in prefix
            else if (&r == &tdm) result = parseTdm(data, size);
            else if (size != 4) result = -17;
            else { running = unsigned(data[0] != 0); result = 0; }
        }
        r.rc = result;
        r.complete = unsigned(!result);
        r.end = now;
    }
};
} // namespace t733::audio

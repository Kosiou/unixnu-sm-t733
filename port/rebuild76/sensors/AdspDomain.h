// SPDX-License-Identifier: BSD-2-Clause-Patent
// QMI SERVREG_NOTIF_QUERY_STATE only. No registration, restart or remote invocation.
#pragma once
#include <stdint.h>

namespace t733::sensors {
struct AdspDomain {
    static constexpr unsigned client = 0x4001, service = 0x42, instance = (74u << 8) | 1u;
    static constexpr unsigned count = 3, query = 0x21;
    enum State : unsigned { Absent, Down, Up, EarlyDown, Uninitialized };
    struct Result { unsigned status = 0, error = 0, state = Absent; };
    Result results[count] {};
    unsigned port = 0, start = 0, last = 0, first = 0, sent = 0, delivered = 0;
    unsigned packets = 0, replies = 0, valid = 0, pending = 0, resumed = 0, resumedAck = 0;
    unsigned drop = 0, dropped = 0;
    int rc = 0;
    bool enabled = false;

    void fault(int v) { if (!rc) rc = v; }
    bool finished() const
    {
        if (!enabled) return true;
        if (!sent) return rc != 0;
        return sent == delivered && dropped && !pending && resumed == resumedAck;
    }
    bool ready() const { return !rc && replies == sent && delivered == sent && !drop; }

    static const char *name(unsigned i)
    {
        switch (i) {
            case 0: return "msm/adsp/root_pd";
            case 1: return "msm/adsp/sensor_pd";
            case 2: return "msm/adsp/audio_pd";
            default: return nullptr;
        }
    }

    unsigned encode(uint8_t *out, unsigned size) const
    {
        const char *path = name(sent);
        if (!path || !out || !enabled || !ready()) return 0;
        unsigned len = 0;
        while (len < 64 && path[len]) ++len;
        // Top-level QMI string is the TLV body, without a NUL or length prefix.
        if (!len || len == 64 || size < len+10) return 0;
        out[0] = 0;
        out[1] = uint8_t(sent+1); out[2] = 0;
        out[3] = query; out[4] = 0;
        out[5] = uint8_t(len+3); out[6] = 0;
        out[7] = 1; out[8] = uint8_t(len); out[9] = 0;
        for (unsigned i = 0; i < len; ++i) out[10+i] = uint8_t(path[i]);
        return len+10;
    }

    static unsigned word(const uint8_t *p) { return p[0] | (unsigned(p[1]) << 8); }

    void receive(const uint32_t *data, unsigned bytes, unsigned confirm, unsigned now)
    {
        ++packets;
        pending += confirm;
        if (!first) first = now;
        if (rc) return;
        const auto *p = reinterpret_cast<const uint8_t *>(data);
        if (!enabled || !sent || sent > count || sent != replies+1 || drop || !p ||
            (bytes != 14 && bytes != 21) || p[0] != 2 || word(p+1) != sent ||
            word(p+3) != query || word(p+5) != bytes-7) return fault(-1);
        Result r {};
        unsigned seen = 0;
        for (unsigned i = 7; i < bytes; i += 7) {
            if (word(p+i+1) != 4) return fault(-2);
            const unsigned lo = word(p+i+3), hi = word(p+i+5);
            if (p[i] == 2 && !(seen & 1)) {
                if (lo > 1 || (!lo && hi)) return fault(-3);
                r.status = lo;
                r.error = hi;
                seen |= 1;
            } else if (p[i] == 16 && !(seen & 2)) {
                switch (lo | (hi << 16)) {
                    case 0x0fffffff: r.state = Down; break;
                    case 0x1fffffff: r.state = Up; break;
                    case 0x2fffffff: r.state = EarlyDown; break;
                    case 0x7fffffff: r.state = Uninitialized; break;
                    default: return fault(-4);
                }
                seen |= 2;
            } else return fault(-5);
        }
        if (!(seen & 1)) return fault(-6);
        if (r.status) r.state = Absent;
        if (r.state != Absent) valid |= 1u << replies;
        results[replies++] = r;
    }
};
} // namespace t733::sensors

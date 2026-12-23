// SPDX-License-Identifier: BSD-2-Clause-Patent
// Validate the fixed prefix, optional header length and command correlation.
#pragma once
#include <stdint.h>

namespace t733::audio {
struct AprReply {
    static constexpr uint32_t basicReply = 0x110e8, accepted = 0x100be;
    static constexpr unsigned bytes = 20;
    unsigned start = 0, end = 0, progress = 0, basic = 0, status = 0, complete = 0;
    unsigned length = 0, header = 0, version = 0, type = 0, flags = 0;
    unsigned sizeMatch = 0, route = 0, reply = 0;
    int rc = 0;

    // 1 for the exact solicited response, 0 for progress, negative on error.
    int prefix(const uint32_t *p, unsigned n, unsigned service, unsigned token,
               unsigned command, unsigned expected, bool stateEvent = false)
    {
        const unsigned adsp = 0x400 | service, apps = 0x500 | service;
        length = n;
        if (!p || n < bytes || (n & 3) || !start || complete) return -1;
        // The fixed prefix carries the opcode. Optional header words
        // precede the payload, even in an otherwise ordinary v0 reply.
        header = ((p[0] >> 4) & 15u) * 4;
        version = p[0] & 15u;
        type = (p[0] >> 8) & 3u;
        flags = unsigned((p[0] & 0xfc00u) != 0);
        sizeMatch = unsigned((p[0] >> 16) == n);
        route = unsigned((p[1] & 255) == (adsp & 255)) |
                unsigned((p[1] & 0xff00) == (adsp & 0xff00)) << 1 |
                unsigned(!(p[1] >> 16)) << 2 |
                unsigned((p[2] & 255) == (apps & 255)) << 3 |
                unsigned((p[2] & 0xff00) == (apps & 0xff00)) << 4 |
                unsigned(!(p[2] >> 16)) << 5 | unsigned(p[3] == token) << 6;
        reply = p[4] == accepted ? 1 : p[4] == basicReply ? 2 : p[4] == expected ? 3 : 0;
        if (!sizeMatch) return -2;
        if (header < bytes || header > n) return -11;
        if (version > 1) return -12;
        // AVCS reports the solicited state as an event. Its progress and
        // BASIC_RSP packets, like other replies, must still be responses.
        if (type != (stateEvent && p[4] == expected ? 0u : 1u)) return -13;
        if ((route & 7) != 7) return -14;
        if ((route & 56) != 56) return -15;
        if (!(route & 64)) return -16;
        const auto *payload = p + header/4;
        const unsigned size = n - header;
        if (p[4] == accepted) {
            if (progress || size != 4 || payload[0] != command) return -3;
            progress = 1;
            return 0;
        }
        if (p[4] == basicReply) {
            if (basic || size != 8 || payload[0] != command) return -4;
            basic = 1;
            status = payload[1];
            // A SET has no separate data response. For a read, a
            // successful BASIC_RSP still cannot complete the request.
            return status ? -5 : (expected == basicReply ? 1 : 0);
        }
        return p[4] == expected ? 1 : -6;
    }
};
} // namespace t733::audio

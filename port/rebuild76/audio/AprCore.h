// SPDX-License-Identifier: BSD-2-Clause-Patent
// Read-only, single-shot APR core discovery. No graph, session or audio data.
#pragma once
#include "AprPort.h"

namespace t733::audio {
struct AprCore : AprReply {
    static constexpr uint32_t getVersion = 0x1292c, versionReply = 0x1292d;
    static constexpr uint32_t apps = 0x503, adsp = 0x403;
    static constexpr unsigned maxServices = 25;
    unsigned services = 0, mask = 0, afe = 0, asmApi = 0, adm = 0;
    AprPort port {};

    // APR v0, sequential command, both ports and the token are zero.
    template<class Reply> bool send(Reply &out, unsigned now)
    {
        if (!now || start || rc) return false;
        out.put((bytes << 16) | 0x250, apps);
        out.put(adsp, 0);
        out.put(getVersion, 0); // four padding bytes in the GLINK frame
        start = now;
        return true;
    }

    // Do not retain the firmware build tuple, unknown service IDs or data.
    int decode(const uint32_t *p, unsigned n)
    {
        const int result = prefix(p, n, 3, 0, getVersion, versionReply);
        if (result != 1) return result;
        const auto *payload = p + header/4;
        const unsigned size = n - header;
        if (size < 20) return -6;
        const unsigned count = payload[4];
        if (!count || count > maxServices || size != 20 + count*12) return -7;
        unsigned seen = 0, front = 0, stream = 0, device = 0;
        for (unsigned i = 0; i < count; ++i) {
            const unsigned id = payload[5+i*3], api = payload[6+i*3];
            for (unsigned j = 0; j < i; ++j)
                if (payload[5+j*3] == id) return -8;
            switch (id) {
                case 3: seen |= 1; break;
                case 4: seen |= 2; front = api; break;
                case 7: seen |= 4; stream = api; break;
                case 8: seen |= 8; device = api; break;
                default: break;
            }
        }
        mask = seen;
        services = count;
        afe = front;
        asmApi = stream;
        adm = device;
        complete = 1;
        return 0;
    }

    void receive(const uint32_t *p, unsigned n, unsigned now)
    {
        if (port.ready.start) return port.receive(p, n, now);
        if (rc || complete) return;
        rc = decode(p, n);
        if (complete || rc) end = now;
    }
};
} // namespace t733::audio

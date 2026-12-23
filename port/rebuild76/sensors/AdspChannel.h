// SPDX-License-Identifier: BSD-2-Clause-Patent
// Optional LPASS endpoints share the ring, never the intent namespace.
#pragma once
#include "AdspLink.h"
#include "../audio/AprCore.h"

namespace t733::sensors {
struct AdspChannel {
    static constexpr unsigned capacity = 1024, intents = 5;
    unsigned local = 0, remote = 0, opened = 0, offered = 0;
    unsigned remoteOffers = 0, intent = 0, space = 0, request = 0, accepted = 0;
    unsigned received = 0, sent = 0, delivered = 0, reused = 0, grants = 0, denied = 0;
    unsigned closing = 0, ack = 0, peer = 0, newOpen = 0;
    unsigned seen[128] {};
    int rc = 0;

    bool owns(unsigned id) const { return local && remote == id; }
    bool done() const { return !local || (closing && ack && peer); }
    bool fault(int code) { if (!rc) rc = code; return false; }
    static unsigned op(unsigned cmd, unsigned id) { return cmd | (id << 16); }

    template<class Reply, unsigned N> bool open(Reply &out, unsigned host, unsigned id,
                                              const char (&name)[N])
    {
        static_assert(N >= 2 && N <= 32);
        if (local) {
            // The old endpoint no longer owns a pipe. Do not re-accept it.
            if (!done() || newOpen) return fault(-1);
            newOpen = 1;
            return true;
        }
        local = host;
        remote = id;
        out.put(op(4, remote), 0);
        out.put(op(2, local), N);
        for (unsigned i = 0; i < N; i += 8) {
            uint32_t words[2] {};
            for (unsigned j = 0; j < 8 && i+j < N; ++j)
                words[j/4] |= uint32_t(uint8_t(name[i+j])) << (8*(j%4));
            out.put(words[0], words[1]);
        }
        return true;
    }

    // OPEN_ACK and CLOSE_ACK carry the local ID. Incoming commands carry
    // the remote ID. The numbers may overlap across directions.
    bool handles(unsigned cmd, unsigned id) const
    {
        return local && id == ((cmd == 4 || cmd == 11) ? local : remote);
    }

    template<class Reply> bool dispatch(Reply &out, unsigned cmd, unsigned arg, const uint32_t *frame,
                                         unsigned now, audio::AprCore *core)
    {
        if (cmd == 4 && !opened && !arg) {
            opened = 1;
            out.put(op(5, local), intents);
            for (unsigned i = 1; i <= intents; ++i) out.put(capacity, i);
            offered = intents;
            return true;
        }
        if (cmd == 11 && closing && !ack && !arg) { ack = 1; return true; }
        if (peer) return fault(-2);
        if (cmd == 3 && !arg) {
            out.put(op(11, remote), 0);
            peer = 1;
            if (!closing) close(out);
            return true;
        }
        if (cmd == 15) return true;
        if (cmd == 5) {
            for (unsigned i = 0; i < arg; ++i) {
                const unsigned bytes = frame[2+i*2], iid = frame[3+i*2];
                if (!bytes || remoteOffers >= 128) return fault(-3);
                for (unsigned j = 0; j < remoteOffers; ++j)
                    if (seen[j] == iid) return fault(-4);
                seen[remoteOffers++] = iid;
                const unsigned preferred = core && core->port.enabled ? core->port.maxBytes() :
                                           audio::AprReply::bytes;
                if (core && !sent && bytes >= core->bytes &&
                    (!space || (bytes >= preferred && (space < preferred || bytes < space)) ||
                     (space < preferred && bytes < space))) {
                    space = bytes;
                    intent = iid;
                }
            }
            return true;
        }
        if (!opened) return fault(-5);
        if (cmd == 7 && arg) {
            const bool grant = !closing && offered && arg <= capacity;
            out.put(op(8, local), unsigned(grant));
            if (grant) ++grants;
            else ++denied;
            return true;
        }
        if (cmd == 8 && request && !accepted && arg <= 1) {
            accepted = arg ? 1 : 2;
            return true;
        }
        if ((cmd == 6 || cmd == 14) && sent && arg == intent) {
            if (delivered)
                return (core && core->port.acknowledge(cmd == 14)) || fault(-8);
            delivered = 1;
            reused = unsigned(cmd == 14);
            return true;
        }
        if (cmd == 9 && arg && arg <= offered && frame[2] <= capacity) {
            ++received;
            if (core) core->receive(frame+4, frame[2], now);
            // FastRPC has no live invocations. Never interpret its payload.
            out.put(op(14, local), arg);
            return true;
        }
        return fault(-6);
    }

    // Version always precedes port traffic, and is only submitted once.
    template<class Reply> bool version(Reply &out, audio::AprCore &core, unsigned now)
    {
        if (!opened || peer || closing || sent || core.rc) return true;
        if (accepted == 2) { core.rc = -9; return true; }
        if (!space) {
            if (!request) {
                out.put(op(7, local), core.port.enabled ? core.port.maxBytes() : core.bytes);
                request = 1;
            }
            return true;
        }
        if (request && !accepted) return true;
        out.put(op(9, local), intent);
        out.put(core.bytes, 0);
        if (!core.send(out, now)) return fault(-7);
        sent = 1;
        return true;
    }

    template<class Reply> bool queryPort(Reply &out, audio::AprCore &core, unsigned now)
    {
        if (!opened || peer || closing || !sent || !delivered || !reused ||
            core.rc || !core.complete || (core.mask & 3) != 3 || core.afe != 10) return true;
        const unsigned size = core.port.due(now);
        if (!size || size > space) return true;
        out.put(op(9, local), intent);
        out.put(size, 0);
        return core.port.send(out, size, now) || fault(-9);
    }
    template<class Reply> void close(Reply &out)
    {
        if (local && !closing) {
            out.put(op(3, local), 0);
            closing = 1;
        }
    }
};
} // namespace t733::sensors

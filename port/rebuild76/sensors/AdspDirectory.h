// SPDX-License-Identifier: BSD-2-Clause-Patent
// QRTR control messages on the authenticated SM-T733 LPASS edge.
#pragma once
#include <stdint.h>
#include "SscLookup.h"
#include "AdspDomain.h"

namespace t733::sensors {
struct AdspDirectory {
    static constexpr unsigned local = 1, control = 0xfffffffeu;
    static constexpr unsigned routerHello = 2, newServer = 4, delServer = 5;
    static constexpr unsigned limit = 128;
    struct Entry {
        unsigned service, instance, port;
    };
    Entry entries[limit] {};
    unsigned node = 0, version = 0, hellos = 0;
    unsigned active = 0, announced = 0, duplicates = 0, removed = 0, unknownDeletes = 0;
    unsigned kind = 0, length = 0, confirms = 0;
    SscLookup ssc {};
    AdspDomain domains {};
    bool bound = false;

    unsigned domainPort() const
    {
        if (!bound || !domains.enabled) return 0;
        unsigned port = 0;
        for (unsigned i = 0; i < active; ++i) {
            const Entry &s = entries[i];
            if (s.service != AdspDomain::service || s.instance != AdspDomain::instance) continue;
            if (port || !s.port || s.port == ssc.port) return 0;
            port = s.port;
        }
        return port;
    }

    unsigned clientPort() const
    {
        if (!bound) return 0;
        unsigned port = 0;
        for (unsigned i = 0; i < active; ++i) {
            const Entry &s = entries[i];
            if (s.service != 0x190) continue;
            if (port || (s.instance & 255) != 1 || !s.port) return 0;
            port = s.port;
        }
        return port;
    }

    static bool controlPort(unsigned port)
    {
        return port == control || port == 65535 || port == 65534;
    }

    // Bind only to the sender of this edge's HELLO. Accept declarations
    // only for that same sender. Do not retain control payloads or names.
    int receive(const uint32_t *packet, unsigned bytes, unsigned now)
    {
        if (!packet || bytes < 20 || bytes > 2048 || (bytes & 3)) return -51;
        const unsigned v = packet[0] & 255;
        unsigned src, dst, header, srcPort, dstPort, confirm;
        if (packet[0] == 1 && bytes >= 36) {
            header = 32;
            kind = packet[1];
            src = packet[2];
            srcPort = packet[3];
            confirm = packet[4];
            length = packet[5];
            dst = packet[6];
            dstPort = packet[7];
        } else if (v == 3) {
            header = 16 + (packet[0] >> 24);
            kind = (packet[0] >> 8) & 255;
            confirm = (packet[0] >> 16) & 255;
            length = packet[1];
            src = packet[2] & 65535;
            srcPort = packet[2] >> 16;
            dst = packet[3] & 65535;
            dstPort = packet[3] >> 16;
            if (dst == 65535) dst = ~0u;
        } else return -52;
        if (src == local || src == ~0u || src == 65535 || (dst != local && dst != ~0u) ||
            confirm > 1 || (header & 3) || length < 4 || length > 2048 ||
            header + ((length + 3) & ~3u) != bytes) return -53;
        if (bound && node != src) return -54;
        const auto *p = packet + header/4;
        if (kind == 7) { // QRTR RESUME_TX for the current SSC endpoint
            if (!bound || !ssc.sent || !ssc.port || confirm || length != 20 ||
                dst != local || (dstPort != SscLookup::client && !controlPort(dstPort)) ||
                (srcPort != ssc.port && !controlPort(srcPort)) || p[0] != 7 ||
                p[1] != node || p[2] != ssc.port || ssc.confirmAck >= ssc.confirmSent) return -70;
            ++ssc.confirmAck;
            ssc.flow = 0;
            return 0;
        }
        if (kind == 1) {
            if (domains.enabled && dst == local && dstPort == AdspDomain::client) {
                if (!domains.sent || !domains.port || srcPort != domains.port ||
                    srcPort != domainPort()) return -71;
                confirms += confirm;
                domains.receive(p, length, confirm, now);
                return 0;
            }
            if (dst != local || dstPort != SscLookup::client || !ssc.sent || !ssc.port ||
                srcPort != ssc.port || srcPort != clientPort()) return -66;
            confirms += confirm;
            ssc.receive(p, length, confirm, now);
            return 0;
        }
        if (!controlPort(srcPort) || !controlPort(dstPort)) return -53;
        if (p[0] != kind) return -55;
        confirms += confirm;
        if (kind == routerHello) {
            if (length != 4 && length != 20) return -56;
            ++hellos;
            node = src;
            version = v;
            bound = true;
            return 0;
        }
        if (!bound || (kind != newServer && kind != delServer) || length != 20) return -57;
        if (p[3] != node || p[4] == ~0u || controlPort(p[4])) return -58;
        const Entry entry {p[1], p[2], p[4]};
        if (kind == newServer) ++announced;
        for (unsigned i = 0; i < active; ++i) {
            if (entries[i].port != entry.port) continue;
            if (entries[i].service != entry.service || entries[i].instance != entry.instance)
                return -59;
            if (kind == newServer) ++duplicates;
            else {
                entries[i] = entries[--active];
                entries[active] = {};
                ++removed;
            }
            return 0;
        }
        if (kind == delServer) { ++unknownDeletes; return 0; }
        if (active >= limit) return -60;
        entries[active++] = entry;
        return 0;
    }

    struct Services {
        unsigned mask = 0, ssc = 0, major = 0;
    };
    Services services() const
    {
        Services out {};
        for (unsigned i = 0; i < active; ++i) {
            const auto &entry = entries[i];
            // Check the board-specific SSCTL instance, not every
            // registration of 0x2b. No port or node enters the record.
            switch (entry.service) {
                case 0x2b: if (entry.instance == 0x1402) out.mask |= 1; break;
                case 0x40: out.mask |= 2; break;
                case 0x42: out.mask |= 4; break;
                case 0x51: out.mask |= 8; break;
                case 0x190:
                    out.mask |= 16;
                    ++out.ssc;
                    out.major = out.ssc == 1 ? entry.instance & 255 : 0;
                    break;
                default: break;
            }
        }
        return out;
    }
};
} // namespace t733::sensors

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Inside se7. Fixed commands. Mode 9 and above permit one standard
// HCI Reset, only on the identified controller and with advertised support.
// Length excludes status and H4 event headers.
namespace hci {
struct Query {
    unsigned op, bit, length;
};
constexpr Query queries[] = {
    {0x1001, 115,  8}, // Local version
    {0x1002, 116, 64}, // Supported commands
    {0x1003, 117,  8}, // Local features
    {0x1005, 119,  7}, // ACL and synchronous buffers
    {0x2002, 201,  3}, // LE buffers, v1
    {0x2003, 202,  8}, // LE features
    {0x201c, 227,  8}, // LE states
    {0x202f, 283,  8}, // LE maximum data length
    {0x0c03,  47,  0}, // Controller-local HCI Reset
    {0x0c19,  62,  1}, // Read Scan Enable
    {0x0c66, 184,  1}, // Read Flow Control Mode
    {0x0c6c, 197,  2}, // Read LE Host Supported
    {0x1004, 118, 10}, // Read Local Extended Features, page 0
    {0x1004, 118, 10}, // page 1, host flags
    {0x1004, 118, 10}, // page 2, controller flags
    {0x0c55, 141,  1}, // Read Simple Pairing Mode
    {0x0c79, 258,  1}  // Read Secure Connections Host Support
};
constexpr unsigned readCount = 8;
constexpr unsigned startupCount = 12;
constexpr unsigned queryCount = sizeof(queries) / sizeof(queries[0]);
static_assert(queryCount == 17 && queries[readCount].op == 0x0c03 &&
              queries[startupCount].op == 0x1004 && queries[startupCount+2].op == 0x1004);

struct Reply {
    static constexpr unsigned length = 7 + 64;
    Query spec;
    uint8_t payload[64];
    unsigned consumed, error, kind, total, credit, result;

    bool accept(uint8_t byte)
    {
        if (error) return false;
        const unsigned pos = consumed++;
        if (pos >= length || (pos > 2 && pos >= total)) error = 1;
        else if (pos == 0) {
            if (byte != 4) error = 2;
        } else if (pos == 1) {
            if (byte != 0x0e && byte != 0x0f) error = 3;
            else kind = byte;
        } else if (pos == 2) {
            // A rejected command may have only the status parameter.
            if (byte != 4 && !(kind == 0x0e && byte == 4 + spec.length)) error = 4;
            else total = 3 + byte;
        } else if (kind == 0x0f) {
            if (pos == 3) result = byte;
            else if (pos == 4) credit = byte;
            else if (byte != uint8_t(spec.op >> (8 * (pos - 5)))) error = 5;
        } else if (pos == 3) credit = byte;
        else if (pos == 4 || pos == 5) {
            if (byte != uint8_t(spec.op >> (8 * (pos - 4)))) error = 5;
        } else if (pos == 6) {
            result = byte;
            if (!result && total != 7 + spec.length) error = 6;
        } else payload[pos - 7] = byte;
        return !error;
    }

    bool complete() const { return !error && total && consumed == total; }

    unsigned half(unsigned pos) const
    {
        return unsigned(payload[pos]) | (unsigned(payload[pos + 1]) << 8);
    }

    bool feature(unsigned bit) const
    {
        return (bit / 8 < spec.length) && (payload[bit / 8] & (1u << (bit % 8)));
    }

    unsigned population() const
    {
        unsigned n = 0;
        for (unsigned i = 0; i < 8 * spec.length; ++i) n += unsigned(feature(i));
        return n;
    }
};

struct Capabilities {
    unsigned sent, done, skipped, available, step, op;
    unsigned groups, words, received, kind, credit, result, parse;
    unsigned hciVer, hciRev, lmpVer, company, subver, commands;
    unsigned bredr, le, ssp, features;
    unsigned acl, sco, aclCount, scoCount, leSize, leCount;
    unsigned leFeatures, dle, phy2, coded, extAdv, states;
    unsigned txMax, txTime, rxMax, rxTime;
    unsigned limit, scan, flow, leHost, simultaneous;
    uint8_t base[8];
    unsigned extended, pages, maximum, hostFlags, secure, pairing, hostSecure;
    unsigned transmitted;
    bool attempted;
    int rc;

    bool allowed(unsigned pos) const
    {
        if (pos < 2) return true;
        if (!(available & (1u << pos))) return false;
        if (pos >= readCount) {
            // WPSS66 established both the ROM tuple and all eight replies.
            // A different command set, vendor or transport is read-only.
            if ((done & 0xff) != 0xff || company != 29 || hciVer != 11 ||
                lmpVer != 11 || subver != 0x24c7 || (available & 0xff) != 0xfd)
                return false;
            if (pos == readCount) return true;
            if (pos >= startupCount) {
                if ((done & 0xbffu) != 0xbffu || scan || !extended || !bredr) return false;
                const unsigned n = pos - startupCount;
                if (n < 3) return n <= maximum && pages == (1u << n) - 1;
                if (n == 3) return (pages & 2) && ssp;
                return (pages & 6) == 6 && secure;
            }
            return (done & (1u << readCount)) && !scan;
        }
        if (pos == 3 && !bredr) return false;
        if (pos >= 4 && !le) return false;
        if (pos == 7 && !dle) return false;
        return true;
    }

    int record(const Reply &event)
    {
        if (!event.complete()) return -84;
        kind = event.kind;
        credit = event.credit;
        result = event.result;
        if (result || kind != 0x0e) return -6;
        const auto &p = event.payload;
        switch (event.spec.op) {
        case 0x1001:
            hciVer = p[0]; hciRev = event.half(1); lmpVer = p[3];
            company = event.half(4); subver = event.half(6);
            break;
        case 0x1002:
            commands = event.population();
            for (unsigned i = 0; i < limit; ++i)
                if (event.feature(queries[i].bit)) available |= 1u << i;
            break;
        case 0x1003:
            features = event.population();
            bredr = !event.feature(37); le = event.feature(38); ssp = event.feature(51);
            extended = event.feature(63);
            for (unsigned j = 0; j < 8; ++j) base[j] = p[j];
            break;
        case 0x1004: {
            const unsigned page = step - 1 - startupCount;
            if (page > 2 || p[0] != page || p[1] < page || (page && p[1] != maximum)) return -84;
            if (!page) {
                for (unsigned j = 0; j < 8; ++j) if (base[j] != p[2+j]) return -84;
                maximum = p[1];
            } else if (page == 1) {
                if (((p[2] >> 1) & 1) != leHost || ((p[2] >> 2) & 1) != simultaneous) return -84;
                hostFlags = p[2] & 15;
            } else secure = p[3] & 1;
            pages |= 1u << page;
            break;
        }
        case 0x0c55:
            if (p[0] != (hostFlags & 1)) return -84;
            pairing = p[0];
            break;
        case 0x0c79:
            if (p[0] != ((hostFlags >> 3) & 1)) return -84;
            hostSecure = p[0];
            break;
        case 0x1005:
            acl = event.half(0); sco = p[2];
            aclCount = event.half(3); scoCount = event.half(5);
            break;
        case 0x2002:
            leSize = event.half(0); leCount = p[2];
            break;
        case 0x2003:
            leFeatures = event.population();
            dle = event.feature(5); phy2 = event.feature(8);
            coded = event.feature(11); extAdv = event.feature(12);
            break;
        case 0x201c:
            states = event.population();
            break;
        case 0x202f:
            txMax = event.half(0); txTime = event.half(2);
            rxMax = event.half(4); rxTime = event.half(6);
            break;
        case 0x0c03:
            break;
        case 0x0c19:
            scan = p[0];
            break;
        case 0x0c66:
            flow = p[0];
            break;
        case 0x0c6c:
            leHost = p[0]; simultaneous = p[1];
            break;
        default: return -22;
        }
        return 0;
    }

    void report() const
    {
        printf("T733 BTCAP: rc=%d step=%u op=%x sent=%x done=%x skipped=%x available=%x\n",
               rc, step, op, sent, done, skipped, available);
        printf("T733 BTCAP: rx=%u groups=%u words=%u event=%x credit=%u status=%u parse=%u\n",
               received, groups, words, kind, credit, result, parse);
        if (done & 1)
            printf("T733 BTCAP: hci=%u rev=%x lmp=%u company=%u subver=%x\n",
                   hciVer, hciRev, lmpVer, company, subver);
        if (done & 2)
            printf("T733 BTCAP: commands=%u features=%u bredr=%u le=%u ssp=%u\n",
                   commands, features, bredr, le, ssp);
        if (done & 0x18)
            printf("T733 BTCAP: acl=%u/%u sco=%u/%u le=%u/%u\n",
                   acl, aclCount, sco, scoCount, leSize, leCount);
        if (done & 0x60)
            printf("T733 BTCAP: le_features=%u dle=%u phy2=%u coded=%u extadv=%u states=%u\n",
                   leFeatures, dle, phy2, coded, extAdv, states);
        if (done & 0x80)
            printf("T733 BTCAP: tx=%u/%u rx=%u/%u\n", txMax, txTime, rxMax, rxTime);
        if (done & 0x100)
            printf("T733 BTCAP: reset=%u scan=%u flow=%u lehost=%u simultaneous=%u\n",
                   unsigned((done >> 8) & 1), scan, flow, leHost, simultaneous);
        if (limit >= queryCount)
            printf("T733 BTCAP: txbytes=%u extended=%u pages=%x max=%u flags=%x secure=%u pairing=%u hostsecure=%u\n",
                   transmitted, extended, pages, maximum, hostFlags, secure, pairing, hostSecure);
    }
};
} // namespace hci

// SPDX-License-Identifier: BSD-2-Clause-Patent
// Sequential metadata-only lookups on one verified SSC service.
#pragma once
#include <stdint.h>

namespace t733::sensors {
struct SscLookup {
    static constexpr unsigned client = 0x4000;
    static constexpr uint64_t lookup = 0xababababababababULL;
    static constexpr unsigned maxPayload = 1000;
    static constexpr unsigned requestId = 0x20, reportId = 0x21;
    static constexpr unsigned types = 8;
    static const char *name(unsigned i)
    {
        switch (i) {
            case 0: return "accel";
            case 1: return "suid";
            case 2: return "timer";
            case 3: return "registry";
            case 4: return "async_com_port";
            case 5: return "gyro";
            case 6: return "mag";
            case 7: return "ambient_light";
            default: return nullptr;
        }
    }
    unsigned target = 1, lastMs = 0, complete = 0, present = 0, terminated = 0;
    unsigned counts[types] {};
    unsigned flow = 0, confirmSent = 0, confirmAck = 0;
    bool metadata = false;
    unsigned singles = 0, requests = 0, received = 0, typeMask = 0;
    unsigned known = 0, available = 0, classified = 0, physical = 0;
    unsigned attrEvents = 0, attrCount = 0, attrMs = 0;
    unsigned index[types] {};

    // One transaction at a time. After discovery, request metadata only
    // for unambiguous results from this session, once per type.
    unsigned total() const { return target + requests; }
    unsigned requested(unsigned count) const
    {
        unsigned mask = 0;
        for (unsigned i = target; i < count && i < total(); ++i) mask |= 1u << index[i-target];
        return mask;
    }
    bool nextReady() const
    {
        const unsigned n = sent > target ? target : sent;
        return !rc && sent && sent == delivered && replies == sent && identified &&
               complete == ((1u << n) - 1) && received == requested(sent) &&
               !status && !error && !result && !faults;
    }

    bool due(unsigned now) const
    {
        if (rc || sent >= total() || (sent && !nextReady()) || flow >= 10) return false;
        if (metadata) return !sent ? now >= 12000 : now >= lastMs + 200;
        return now >= (sent ? 900 + (sent-1)*450 : 750);
    }

    unsigned port = 0, sent = 0, delivered = 0, sentMs = 0, firstMs = 0;
    unsigned packets = 0, replies = 0, flags = 0, status = 0, error = 0, result = 0;
    unsigned indications = 0, events = 0, lists = 0, found = 0, discoveries = 0;
    unsigned faults = 0, reason = 0, resumed = 0, resumedAck = 0;
    unsigned drop = 0, dropped = 0, pending = 0;
    bool identified = false;
    uint64_t identity = 0;
    int rc = 0;

    void fault(int code) { if (!rc) rc = code; }
    bool answered() const
    {
        return sent == total() && nextReady();
    }

    // Four nested lengths all fit in one byte for the fixed query.
    // The QRTR sender owns the zeroed word-aligned padding.
    unsigned encode(uint8_t *out, unsigned size) const
    {
        if (sent >= total()) return 0;
        const bool attr = sent >= target;
        const unsigned slot = attr ? index[sent-target] : sent;
        const char *type = name(slot);
        if (!type || (attr && (!metadata || !(singles & (1u << slot))))) return 0;
        unsigned len = 0;
        while (len < 32 && type[len]) ++len;
        if (!len || len == 32) return 0;
        if (target > 1) ++len; // Qualcomm suidLookUp sends the trailing NUL
        const unsigned payload = attr ? 2 : len+6;
        const unsigned message = 20+5+6+2+2+payload;
        const unsigned tlvs = 3+2+message;
        if (tlvs >= 128 || !out || size < 7+tlvs) return 0;
        unsigned n = 0;
        auto byte = [&](unsigned x) { out[n++] = uint8_t(x); };
        auto le16 = [&](unsigned x) { byte(x); byte(x >> 8); };
        byte(0); le16(sent+1); le16(requestId); le16(tlvs);
        byte(1); le16(2+message); le16(message);
        byte(10); byte(18);
        for (unsigned tag = 9; tag <= 17; tag += 8) {
            byte(tag);
            const uint64_t part = attr ? (tag == 9 ? ids[slot].low : ids[slot].high) : lookup;
            for (unsigned i = 0; i < 8; ++i) byte(unsigned(part >> (i*8)));
        }
        byte(21); le16(attr ? 1 : 512); le16(0);        // SNS_STD_ATTR_REQ or SNS_SUID_REQ
        byte(26); byte(4); byte(8); byte(1); byte(16); byte(0); // APSS, wake-up
        byte(34); byte(payload+2); byte(18); byte(payload);
        if (attr) {
            byte(16); byte(0);                         // stock register_updates = false
        } else {
            byte(10); byte(len);
            for (unsigned i = 0; i < len; ++i) byte(type[i]);
            byte(16); byte(0); byte(24); byte(0);       // no updates, all matches
        }
        return n == 7+tlvs ? n : 0;
    }

    static unsigned u16(const uint8_t *p) { return p[0] | (unsigned(p[1]) << 8); }
    static unsigned u32(const uint8_t *p) { return u16(p) | (u16(p+2) << 16); }
    static uint64_t u64(const uint8_t *p) { return u32(p) | (uint64_t(u32(p+4)) << 32); }

    // This schema has only small field numbers and bounded lengths.
    // Accept a complete field, never a truncated tag, length or scalar.
    struct View {
        const uint8_t *p = nullptr;
        unsigned n = 0;
        bool take(unsigned bytes, View &out)
        {
            if (bytes > n) return false;
            out = {p, bytes};
            p += bytes;
            n -= bytes;
            return true;
        }
        bool small(unsigned &x)
        {
            if (!n) return false;
            x = *p++; --n;
            if (x < 128) return true;
            if (!n || !*p || *p >= 128) return false;
            x = (x & 127) | (unsigned(*p++) << 7);
            --n;
            return true;
        }
        bool field(unsigned &tag, View &value)
        {
            if (!n || !*p || *p >= 128) return false;
            tag = *p++; --n;
            unsigned len = 0;
            switch (tag & 7) {
                case 1: return take(8, value);
                case 2: return small(len) && take(len, value);
                case 5: return take(4, value);
                default: return false;
            }
        }
    };

    struct Suid {
        uint64_t low = 0, high = 0;
        bool read(View v)
        {
            unsigned tag, mask = 0;
            View x {};
            while (v.n) {
                if (!v.field(tag, x)) return false;
                if (tag == 9 && !(mask & 1)) { low = u64(x.p); mask |= 1; }
                else if (tag == 17 && !(mask & 2)) { high = u64(x.p); mask |= 2; }
                else return false;
            }
            return mask == 3 && (low || high);
        }
        bool root() const { return low == lookup && high == lookup; }
        bool same(const Suid &other) const { return low == other.low && high == other.high; }
    };
    Suid ids[types] {};

    static bool matches(View x, unsigned slot)
    {
        const char *type = name(slot);
        if (!type) return false;
        unsigned len = 0;
        while (len < 32 && type[len]) ++len;
        if (len == 32 || (x.n != len && x.n != len+1)) return false;
        for (unsigned i = 0; i < x.n; ++i)
            if (x.p[i] != uint8_t(type[i])) return false;
        return true;
    }

    int listing(View v)
    {
        unsigned tag, count = 0;
        bool named = false, nul = false;
        if (!sent || sent > target) return -114;
        const unsigned slot = sent-1;
        View x {};
        Suid values[8] {};
        while (v.n) {
            if (!v.field(tag, x)) return -114;
            if (tag == 10 && !named) {
                if (!matches(x, slot)) return -115;
                nul = x.n && !x.p[x.n-1];
                named = true;
            } else if (tag == 18 && count < 8) {
                auto &s = values[count];
                if (!s.read(x) || (s.root() != (slot == 1))) return -116;
                for (unsigned i = 0; i < count; ++i)
                    if (values[i].same(s)) return -117;
                ++count;
            } else return -118;
        }
        if (!named || (complete & (1u << slot))) return -119;
        if (metadata && count == 1) {
            for (unsigned i = 0; i < requests; ++i)
                if (values[0].same(ids[index[i]])) return -128;
            if (requests >= types) return -128;
            ids[slot] = values[0];
            index[requests++] = slot;
            singles |= 1u << slot;
        }
        complete |= 1u << slot;
        if (count) present |= 1u << slot;
        if (nul) terminated |= 1u << slot;
        counts[slot] = count;
        ++lists;
        found += count;
        return 0;
    }

    // Inspect only type and two boolean attributes. Skip every other
    // length-delimited value, including serial numbers, without decoding.
    int attributes(View data)
    {
        if (!metadata || sent <= target || sent > total()) return -129;
        const unsigned slot = index[sent-target-1], bit = 1u << slot;
        unsigned count = 0, seen = 0, yes = 0;
        View attr {}, value {}, item {}, text {};
        while (data.n) {
            unsigned tag, key = 0, fields = 0;
            if (!data.field(tag, attr) || tag != 10 || ++count > 96) return -130;
            while (attr.n) {
                if (*attr.p == 8 && !(fields & 1)) {
                    ++attr.p; --attr.n;
                    if (!attr.small(key)) return -131;
                    fields |= 1;
                } else if (!(fields & 2) && attr.field(tag, value) && tag == 18) fields |= 2;
                else return -132;
            }
            if (fields != 3) return -133;
            if (key != 2 && key != 3 && key != 21) continue;
            const unsigned field = key == 2 ? 1 : key == 3 ? 2 : 4;
            if ((seen & field) || !value.field(tag, item) || tag != 10 || value.n) return -134;
            seen |= field;
            if (key == 2) {
                if (!item.field(tag, text) || tag != 18 || item.n || !matches(text, slot)) return -135;
            } else {
                if (item.n != 2 || item.p[0] != 40 || item.p[1] > 1) return -136;
                if (item.p[1]) yes |= field;
            }
        }
        if (!count || ((seen & 1) && (typeMask & bit)) || ((seen & 2) && (known & bit)) ||
            ((seen & 4) && (classified & bit))) return -137;
        if (seen & 1) typeMask |= bit;
        if (seen & 2) known |= bit;
        if (yes & 2) available |= bit;
        if (seen & 4) classified |= bit;
        if (yes & 4) physical |= bit;
        received |= bit;
        ++attrEvents;
        attrCount += count;
        return 0;
    }

    int event(View v)
    {
        unsigned id = 0, tag, mask = 0;
        View x {}, payload {};
        while (v.n) {
            if (!v.field(tag, x)) return -110;
            if (tag == 13 && !(mask & 1)) { id = u32(x.p); mask |= 1; }
            else if (tag == 17 && !(mask & 2)) mask |= 2; // timestamp discarded
            else if (tag == 26 && !(mask & 4)) { payload = x; mask |= 4; }
            else return -111;
        }
        if (mask != 7) return -112;
        ++events;
        if (id == 768) return listing(payload);
        if (id == 769 && sent <= target && !payload.n) { ++discoveries; return 0; }
        if (id == 128) return attributes(payload);
        if (id == 130 && payload.n && *payload.p == 8) {
            ++payload.p; --payload.n;
            if (!payload.small(reason) || payload.n || reason > 7) return -120;
            ++faults;
            return -121;
        }
        return -113;
    }

    int report(View v)
    {
        View x {}, cursor = v;
        unsigned tag, count = 0;
        bool source = false;
        while (cursor.n) {
            if (!cursor.field(tag, x)) return -106;
            if (tag == 10 && !source) {
                Suid s {};
                if (!s.read(x) || !sent || sent > total()) return -107;
                if (sent <= target ? !s.root() : !s.same(ids[index[sent-target-1]])) return -107;
                source = true;
            } else if (tag == 18 && count < 16) ++count;
            else return -108;
        }
        if (!source || !count) return -109;
        while (v.n) {
            if (!v.field(tag, x)) return -106;
            if (tag == 18) {
                const int code = event(x);
                if (code) return code;
            }
        }
        return 0;
    }

    // The first report can race the response. Bind both to one client
    // within this channel, and never print its ID or the sensor IDs.
    int parse(const uint8_t *p, unsigned n)
    {
        if (n < 7 || u16(p+5) != n-7) return -91;
        const bool reply = p[0] == 2;
        if (reply) {
            if (replies >= sent || u16(p+1) != sent || u16(p+3) != requestId) return -92;
        } else if (p[0] != 4 || u16(p+3) != reportId) return -93;
        View stream {p+7,n-7}, x {}, payload {};
        unsigned mask = 0;
        uint64_t id = 0;
        while (stream.n) {
            if (stream.n < 3) return -94;
            const unsigned kind = stream.p[0], bytes = u16(stream.p+1);
            stream.p += 3;
            stream.n -= 3;
            if (!stream.take(bytes, x)) return -95;
            if (kind == (reply ? 0x10u : 1u) && bytes == 8 && !(mask & 1)) {
                id = u64(x.p); mask |= 1;
            } else if (kind == 2 && !(mask & 2)) {
                if (reply) {
                    if (bytes != 4) return -96;
                    status = u16(x.p); error = u16(x.p+2);
                } else {
                    if (bytes <= 2 || bytes > maxPayload+2 || u16(x.p) != bytes-2) return -97;
                    payload = {x.p+2,bytes-2};
                }
                mask |= 2;
            } else if (reply && kind == 0x11 && bytes == 4 && !(mask & 4)) {
                result = u32(x.p); mask |= 4;
            } else return -98;
        }
        if (!(mask & 2) || (!reply && !(mask & 1))) return -99;
        if (mask & 1) {
            if (identified && identity != id) return -100;
            identity = id;
            identified = true;
        }
        if (reply) {
            ++replies;
            flags = mask;
            return status || error || result ? -101 : 0;
        }
        ++indications;
        return report(payload);
    }

    void receive(const uint32_t *words, unsigned bytes, unsigned confirm, unsigned now)
    {
        if (!packets) firstMs = now;
        ++packets;
        if (confirm) ++pending;
        if (rc) return;
        const int code = parse(reinterpret_cast<const uint8_t *>(words), bytes);
        if (code) fault(code);
    }

    void forget()
    {
        identity = 0;
        for (auto &id : ids) id = {};
    }
};
} // namespace t733::sensors

// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "W9021.h"

namespace W9021 {

static uint16_t bigEndian(const uint8_t *p)
{
    return static_cast<uint16_t>((static_cast<unsigned>(p[0]) << 8) | p[1]);
}

bool identify(const uint8_t *bytes, size_t size, Limits &out)
{
    out = {};
    if (!bytes || size != queryBytes) {
        return false;
    }
    // The first sixteen bytes are a separate report, never part of the ID.
    const uint8_t *p = bytes + 16;
    if (p[0] != 0x0f || p[9] != 0x45) {
        return false;
    }
    Limits result = {
        bigEndian(p + 1), bigEndian(p + 3), bigEndian(p + 5),
        p[11], p[12], p[13], p[15], bigEndian(p + 7)
    };
    if (!result.x || !result.y || !result.pressure || result.pressure > 4095 ||
        !result.tiltX || !result.tiltY || result.tiltX > 127 || result.tiltY > 127 ||
        !result.distance || !result.firmware || result.firmware == 0xffff) {
        return false;
    }
    out = result;
    return true;
}

Packet decode(const Limits &limits, const uint8_t *bytes, size_t size, Sample &out)
{
    out = {};
    if (!bytes || size != eventBytes || !limits.x || !limits.y) {
        return Packet::Invalid;
    }
    const unsigned flags = bytes[0];
    if ((flags & 15) != 1) {
        return Packet::Other;
    }
    // Range exit is valid even when the controller leaves stale or
    // out-of-range data in the position fields.
    if (!(flags & 0x80)) {
        return Packet::ProximityOut;
    }
    Sample next = {
        bigEndian(bytes + 1), bigEndian(bytes + 3),
        static_cast<uint16_t>(bigEndian(bytes + 5) & 4095),
        static_cast<int8_t>(bytes[8]), static_cast<int8_t>(bytes[9]), bytes[7],
        true, (flags & 0x10) != 0, (flags & 0x20) != 0, (flags & 0x40) != 0
    };
    if (next.x > limits.x || next.y > limits.y || next.pressure > limits.pressure ||
        next.tiltX < -limits.tiltX || next.tiltX > limits.tiltX ||
        next.tiltY < -limits.tiltY || next.tiltY > limits.tiltY ||
        next.distance > limits.distance) {
        return Packet::Invalid;
    }
    if (!next.contact) {
        next.pressure = 0;
    }
    out = next;
    return Packet::Position;
}

} // namespace W9021

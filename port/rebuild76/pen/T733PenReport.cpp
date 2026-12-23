// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "T733Pen.h"

namespace T733Pen {

bool supported(const W9021::Limits &limits)
{
    // The SM-T733 uses project 02. Its panel has portrait aspect 10:16
    // after swapping the sensor axes. Allow for small inactive margins.
    return limits.project == 2 && limits.pressure == 4095 &&
           limits.tiltX == 63 && limits.tiltY == 63 && limits.distance == 255 &&
           limits.y && limits.x * 10u >= limits.y * 15u && limits.x * 10u <= limits.y * 17u;
}

static uint16_t normalized(uint16_t input, uint16_t maximum)
{
    return static_cast<uint16_t>((input * 32767u + maximum / 2u) / maximum);
}

static void littleEndian(uint8_t *out, uint16_t value)
{
    out[0] = static_cast<uint8_t>(value);
    out[1] = static_cast<uint8_t>(value >> 8);
}

Report position(const W9021::Limits &limits, const W9021::Sample &point, unsigned transform)
{
    // Board orientation applies to the signed tilt vector as well.
    uint16_t x = normalized(point.y, limits.y);
    uint16_t y = 32767u - normalized(point.x, limits.x);
    int tx = point.tiltY;
    int ty = -point.tiltX;
    // Keep any additional panel transform identical to the FT8203.
    if (transform & 1u) {
        uint16_t saved = x;
        x = y;
        y = saved;
        int tilt = tx;
        tx = ty;
        ty = tilt;
    }
    if (transform & 2u) {
        x = 32767u - x;
        tx = -tx;
    }
    if (transform & 4u) {
        y = 32767u - y;
        ty = -ty;
    }
    Report result = {{reportId}};
    result.bytes[1] = 16u | (point.contact ? 1u : 0u) | (point.barrel ? 2u : 0u) |
                      (point.inverted ? (point.contact ? 12u : 8u) : 0u);
    littleEndian(result.bytes + 2, x);
    littleEndian(result.bytes + 4, y);
    littleEndian(result.bytes + 6, point.pressure);
    result.bytes[8] = point.distance;
    result.bytes[9] = static_cast<uint8_t>(tx);
    result.bytes[10] = static_cast<uint8_t>(ty);
    return result;
}

Report release(const Report &previous)
{
    // Retain just the previous panel position on range exit. Do not
    // synthesize a movement to the origin or keep any tool switch down.
    Report result = {{reportId}};
    for (unsigned i = 2; i < 6; ++i) {
        result.bytes[i] = previous.bytes[i];
    }
    return result;
}

} // namespace T733Pen

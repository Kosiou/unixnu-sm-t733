// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include <stdint.h>
#include <stddef.h>

namespace W9021 {

constexpr size_t queryBytes = 32;
constexpr size_t eventBytes = 17;

// All maxima are inclusive. Never use the display resolution as an EMR
// coordinate limit. The sensor reports its own dimensions at power-up.
struct Limits {
    uint16_t x, y, pressure;
    uint8_t tiltX, tiltY, distance;
    uint8_t project;
    uint16_t firmware;
};

struct Sample {
    uint16_t x, y, pressure;
    int8_t tiltX, tiltY;
    uint8_t distance;
    bool range, contact, barrel, inverted;
};

enum class Packet { Invalid, Other, ProximityOut, Position };

bool identify(const uint8_t *bytes, size_t size, Limits &out);
Packet decode(const Limits &limits, const uint8_t *bytes, size_t size, Sample &out);

} // namespace W9021

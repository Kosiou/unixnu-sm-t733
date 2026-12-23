// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace t733::adc7 {
enum class Result : unsigned { Valid, UnknownChannel, InvalidCode, OutOfRange };
struct Reading {
    uint32_t microvolts;
    int32_t deciC;
};

// These selectors are VADC channel numbers from the board's IIO binding.
constexpr uint16_t battery = 0x14b, charger = 0x14a, blkt = 0x14c;
constexpr unsigned sampleCount = 5;
Result temperature(uint16_t selector, uint32_t microvolts, Reading &out);
Result convert(uint16_t selector, const uint16_t (&samples)[sampleCount], Reading &out);
}

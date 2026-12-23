// SPDX-License-Identifier: BSD-2-Clause-Patent
// T733XXS9DYF1. Structural checks only. PAS authentication is still required.
#pragma once
#include <stdint.h>

namespace t733::sensors::image {
constexpr uint32_t base = 0x84700000, span = 72u << 20;
constexpr uint32_t metadata = 9348, dataBytes = 23372929, zeroBytes = 51495199;
constexpr uint32_t segmentCount = 34, packedBytes = metadata + dataBytes;
static_assert(base + span == 0x88f00000 && span - dataBytes - zeroBytes == 629344);

struct Segment {
    uint32_t offset, source, initialized, length;
};
struct Image {
    Segment segments[segmentCount];
    uint32_t parts, subpage, holes;
};
extern "C" const uint8_t t733_adsp_stock[], t733_adsp_end[];
extern "C" unsigned t733_adsp_layout(Image *result);
} // namespace t733::sensors::image

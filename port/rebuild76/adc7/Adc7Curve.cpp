// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "Adc7Curve.h"

namespace t733::adc7 {
namespace {
constexpr unsigned points = 23;
struct Curve {
    uint16_t selector;
    uint32_t uv[points];
};

#include "Adc7Inputs.inc"
static_assert(sizeof(curves) / sizeof(curves[0]) == 3 && curves[0].selector == battery &&
              curves[1].selector == charger && curves[2].selector == blkt);
} // namespace

Result temperature(uint16_t selector, uint32_t microvolts, Reading &out)
{
    out = {};
    for (const Curve &c : curves) {
        if (c.selector != selector) {
            continue;
        }
        // A disconnected or shorted input must not look like a valid endpoint.
        if (microvolts < c.uv[0] || microvolts > c.uv[points - 1]) {
            return Result::OutOfRange;
        }
        unsigned lo = 0, hi = points - 1;
        while (hi - lo > 1) {
            unsigned mid = (lo + hi) / 2;
            if (c.uv[mid] > microvolts) {
                hi = mid;
            } else {
                lo = mid;
            }
        }
        // The build checks 900, 850, ... -200 for all three tables.
        // Truncate the interpolated difference towards zero, as the vendor does.
        const uint32_t fraction = (50u * (microvolts - c.uv[lo])) / (c.uv[hi] - c.uv[lo]);
        const int64_t deciC = 900 - 50 * int64_t(lo) - int64_t(fraction);
        out = { microvolts, int32_t(deciC) };
        return Result::Valid;
    }
    return Result::UnknownChannel;
}

Result convert(uint16_t selector, const uint16_t (&samples)[sampleCount], Reading &out)
{
    out = {};
    // SCALE_HW_CALIB_DEFAULT is applied to each reading before filtering.
    // Never replace a failed conversion with the previous temperature.
    uint32_t total = 0, smallest = UINT32_MAX, largest = 0;
    for (uint16_t code : samples) {
        if (!code || code > 0x7fff) {
            return Result::InvalidCode;
        }
        uint32_t uv = uint32_t(uint64_t(code) * 1875000u / 0x70e4u);
        if (uv < smallest) {
            smallest = uv;
        }
        if (uv > largest) {
            largest = uv;
        }
        total += uv;
    }
    return temperature(selector, (total - smallest - largest) / (sampleCount - 2), out);
}
} // namespace t733::adc7

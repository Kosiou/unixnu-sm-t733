#pragma once
#include <stdint.h>

namespace t733 {
struct Segment {
    uint32_t offset, fileBytes, memoryBytes;
};
extern "C" bool t733WpssLayout(const uint8_t *mdt, uint32_t bytes, const uint32_t sizes[8],
                               uint32_t base, uint32_t span, Segment out[7]);

struct PeerState {
    uint32_t features, flags, present, kernel, wlan;
    enum : uint32_t { HasKernel = 1, HasWlan = 2 };
    bool ready() const {
        return present == (HasKernel | HasWlan) && (kernel & 2) && !(kernel & 1) &&
               !(wlan & 3) && !(flags & 1);
    }
};
// Inspect an acquired snapshot of SMEM item 617. Does not perform synchronization or MMIO.
extern "C" bool t733WpssPeer(const uint8_t *item, uint32_t bytes, PeerState *out);
} // namespace t733

#pragma once
#include "Smem.h"

namespace t733 {
// A prospective uncached entry in private scratch memory. This is neither a
// live allocator nor a publication procedure. Never memcpy it onto hardware.
struct OutboundPlan {
    uint32_t first, next;
    uint8_t record[16+344]; // SMEM header, 340-byte SMP2P item and 4 padding bytes
};
enum class PlanResult { Prepared, WrongLayout, Active, Unaligned, NoSpace };
PlanResult planOutbound(const WpssState &snapshot, uint32_t low, uint32_t high, OutboundPlan &out);
}

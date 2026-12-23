#pragma once
#include "Wpss.h"

namespace t733 {
constexpr uint32_t kSmemBytes = 2u << 20;
enum class SmemResult : uint32_t {
    Ok, Uninitialized, Version, Table, NoPartition, Partition, Item, Peer, Ring, Changing, Unmapped
};
struct SmemRange { uint32_t offset, length; };
struct WpssState {
    SmemRange partition, inbound, outbound, descriptor, tx, rx;
    PeerState peer;
    uint32_t queuedTx, queuedRx;
    bool queuesPresent() const { return descriptor.length && tx.length && rx.length; }
};
// Input is a stable, little-endian 2 MiB SMEM snapshot or an uncached mapping.
// No fallback to the global heap. Only WPSS metadata and item 617 are sampled.
SmemResult wpssInspect(const volatile uint8_t *base, uint32_t bytes, WpssState &out);
} // namespace t733

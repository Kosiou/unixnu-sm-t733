// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace t733::sensors {
enum class Observation : uint32_t {
    Ok, Unmapped, Header, Table, Missing, Partition, Allocation, Smp2p, Ring, Changing
};

// A completed observation says nothing about the age of the retained state.
// No memory pointers, packet data, raw names or writable handles are returned.
struct Summary {
    uint32_t bytes, inbound, outbound, descriptor, tx, rx;
    uint32_t txPending, rxPending, published, kernels, inboundBits, outboundBits;
};

// Use only an existing, uncached SMEM mapping. The owner must keep it valid
// until this function returns. The observer never requests, resets or kicks a peer.
Observation inspectAdsp(const volatile uint8_t *memory, uint32_t length, Summary &summary);
struct OutboundPlan {
    uint32_t base, low, high, descriptor, tx;
};
// A candidate allocation only. Recheck inside the SMEM lock before any publication.
bool planAdsp(const volatile uint8_t *memory, uint32_t length, OutboundPlan &out);

// All three pointers belong to the running WLAN board. The board owns
// AP-side SMEM publication until it returns to its serving loop.
struct AdspBus {
    volatile uint8_t *smem;
    volatile uint32_t *mutex, *send;
};
struct Publication {
    enum Result : uint32_t {
        Ok, Invalid, Used, Busy, NotAcquired, Stale, Prepare, Changed,
        Commit, Readback, Owner, Unlock
    };
    uint32_t acquired, committed, confirmed, notified, observed, published, kernels;
    bool released;
};
// One new item in the AP-to-ADSP heap. Never reuse or retract an allocation.
extern "C" Publication::Result t733_adsp_publish(AdspBus bus, const OutboundPlan *plan,
                                                  Publication *report);

// All offsets are relative to the same private partition validated at
// publication. The endpoint writes only the AP item it just published.
struct Peer {
    uint32_t inbound, rx, pending, published, kernels, bits, flags, features;
};

// One double-sampled GLINK descriptor. Access is restricted to this caller's
// boot and to a single serving iteration. No persistent mapping is acquired.
struct PipeView {
    volatile uint32_t *descriptor = nullptr, *tx = nullptr;
    const volatile uint32_t *rx = nullptr;
    uint32_t rxBytes = 0, txRead = 0, txWrite = 0, rxRead = 0, rxWrite = 0;
};

struct Endpoint {
    AdspBus bus {};
    OutboundPlan plan {};
    uint32_t inbound = 0, rx = 0, feature = 1, ack = 0, stop = 0;
    uint32_t kicks = 0, negotiated = 0, restarts = 0, response = 0;

    bool attach(AdspBus io, const OutboundPlan &expected, const Publication &pub);
    bool idle() const;
    Observation poll(Peer &peer, PipeView *pipe = nullptr);
    bool requestStop();
    bool clearStop();
private:
    friend struct AdspQueue;
    uint32_t rxBytes = 0;
    bool owned() const;
    bool update(uint32_t word, uint32_t value);
};
} // namespace t733::sensors

extern "C" bool t733_adsp_observe(uint64_t physical, const volatile uint8_t *memory,
                                 uint32_t length);
extern "C" bool t733_adsp_resources(const volatile uint8_t *database, uint32_t length);

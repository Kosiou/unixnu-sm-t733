#pragma once
#include <stdint.h>
namespace t733::ath {
// Supplied only by a compiled board driver. No boot argument, register command
// or external control path may provide addresses, network data or callbacks.
struct Lease {
    uint8_t mac[6];
    unsigned antenna;
    bool (*authorized)(); // read-only ownership, power and board selection check
    // An existing 1 MiB device mapping of the apps SMMU. This grant must
    // reserve slot 9, bank 10 and ASID 11 and remain held through cleanup.
    volatile uint8_t *mapping;
    uint64_t physical;
    unsigned length;
    bool (*ownsContext)();
};
// Sleepable, single caller after IOBSD. No startup registration here.
bool runBoard(const Lease &lease);
}

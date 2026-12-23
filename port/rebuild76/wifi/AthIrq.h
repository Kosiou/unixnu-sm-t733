#pragma once
#include <stdbool.h>
#include <stdint.h>
// Only the platform owner can supply this set after reserving the exact
// disabled SPIs, installing t733_irq_signal and verifying the MSI route.
// No implicit GIC registration. Without a lease the driver keeps polling.
struct t733_irq_lease {
    uint64_t msi;
    unsigned first, count;
    int (*mask)(uint32_t);
    int (*unmask)(uint32_t);
};
int t733_irq_start(const struct t733_irq_lease *);
bool t733_irq_ready(void);
// Only true if the IRQ transport was never started, not even transiently.
bool t733_irq_unused(void);
void t733_irq_signal(void *vector);
int t733_irq_stop(void);

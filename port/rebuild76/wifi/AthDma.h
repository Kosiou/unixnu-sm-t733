#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Called from one lifecycle worker. Prepare builds tables in private RAM only.
// Arm before attempting to program hardware. Once armed, buffers stay pinned
// until reboot, even on failure. The caller must independently verify routing.
bool t733_dma_prepare(void);
void t733_dma_discard_inactive(void);
// Only the lifecycle owner may inspect the never-armed storage.
bool t733_dma_empty(void);
// Verify the boot-lifetime reservations after disabling an armed route.
bool t733_dma_stopped(uint64_t physical);
uint64_t t733_dma_arm(void);
bool t733_dma_publish(uint64_t verified_root);
bool t733_dma_ready(void);
void t733_dma_stop(void);
#ifdef __cplusplus
}
#endif

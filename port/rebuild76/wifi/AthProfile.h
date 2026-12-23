#pragma once
#include <stdint.h>
#include <stdbool.h>
// Set up once before ath11k starts. Firmware storage must outlive the driver.
// Allow station mode only. Do not accept SSIDs, passwords or debug boot arguments.
struct t733_ath_profile {
    const void *regdb,*board;
    unsigned long regdb_size,board_size;
    unsigned antenna;
    bool (*processor_up)(void);
    bool (*stopping)(void);
    bool (*dma_ready)(void);
    bool (*irq_ready)(void);
    uint8_t address[6];
};
#ifdef __cplusplus
extern "C"
#endif
int t733_ath_publish(const struct t733_ath_profile *);

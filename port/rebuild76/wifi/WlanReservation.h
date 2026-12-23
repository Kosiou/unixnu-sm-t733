// SM-T733, private full-driver build only. Keep the Wi-Fi reservation for
// the entire boot, even if PAS, cleanup or the thread that owns it fails.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "RouteLayout.h"
#ifdef __cplusplus
extern "C" {
#endif
struct t733_wlan_window {
    volatile uint8_t *mapping;
    bool (*owned)(void);
};
bool t733_wlan_runtime_open(void);
bool t733_wlan_take_window(struct t733_wlan_window *out);
#ifdef __cplusplus
}
#endif

#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum t733_driver_phase {
    T733_UNUSED,T733_STARTING,T733_SCANNING,T733_PUBLISHING,T733_SERVING,T733_STOPPING,T733_RETURNED
};
struct t733_driver_status {
    enum t733_driver_phase phase;
    int error;
    unsigned channels,stations;
    bool requested,irqStopped,launchFailed;
};
// Invoke only after GLINK is negotiated and its sole owner is ready to
// poll. Keep polling through shutdown. RETURNED does not establish that
// the DSP, rails, DMA or underlying firmware transaction have stopped.
int t733_driver_start(void);
void t733_driver_stop(int error);
struct t733_driver_status t733_driver_status(void);
bool t733_driver_ending(void);
#ifdef __cplusplus
}
#endif

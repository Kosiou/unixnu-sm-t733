#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
// Exactly one radio lifecycle per boot. Claim before any hardware access.
// The authenticated USB worker only requests shutdown and observes its result.
enum t733_return_state { T733_RADIO_WAIT, T733_RADIO_SAFE, T733_RADIO_FAULT };
bool t733_radio_claim(void);
bool t733_radio_owned(void);
bool t733_radio_requested(void);
void t733_radio_finish(bool clean);
enum t733_return_state t733_radio_request(void);
#ifdef __cplusplus
}
#endif

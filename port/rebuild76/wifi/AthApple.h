#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define T733_WIFI_SET 0x802869c8ul
#define T733_WIFI_GET 0xc02869c9ul
// 21H461 IO80211 on arm64. See audit-apple.py. Only en0 is supported.
struct t733_apple_req {
    char name[16];
    int32_t type,value;
    uint32_t size,reserved;
    uint64_t address;
};
// Last completed SET 20. Queued is not proof of association.
enum t733_selection_stage {
    T733_SEL_NONE, T733_SEL_GATE, T733_SEL_FORMAT, T733_SEL_SCAN,
    T733_SEL_AUTH, T733_SEL_LOOKUP, T733_SEL_STATION, T733_SEL_QUEUED
};
// Aggregate control path activity. No user buffers or identifying data.
struct t733_apple_stats {
    unsigned denied,gets,sets,scans,results,joins,unsupported,last_unsupported;
    unsigned config_binds,config_reads,attempts,leaves,last_unsupported_set;
    unsigned selection_stage;
    int selection_error;
    unsigned matched,eligible,restricted;
    unsigned config_denied,config_failed;
    unsigned config_failed_get;
    int config_error;
    unsigned config_step,config_idle,config_busy;
    unsigned get_property,set_property,other_get,other_set;
    unsigned last_other_get,last_other_set;
    unsigned channels_ok,channels_failed,channels_count,channels_low,channels_passive;
    int channels_error;
    unsigned get_locale,set_locale,last_query,last_command;
    unsigned scan_connected,scan_busy,scan_off,scan_failed;
    unsigned leave_failed,power_on,power_off,power_failed;
    int scan_error,leave_error,power_error;
    unsigned scan_events,join_events,link_events,power_events,post_ok,post_failed;
    int post_error;
};
enum t733_wifi_client { T733_WIFI_NONE, T733_WIFI_MANAGER, T733_WIFI_CONFIG };
enum t733_wifi_client t733_apple_client(void);
struct t733_apple_stats t733_apple_stats(void);
int t733_apple_ioctl(unsigned long command,void *arg);
void t733_apple_event(unsigned event,int status);
#ifdef __cplusplus
}
#endif

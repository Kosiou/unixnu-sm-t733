#pragma once
#include <sys/hakios.sta.h>
#ifdef __cplusplus
extern "C" {
#endif
#define T733_BSS_MAX 128
struct t733_scan_info {
    uint64_t generation;
    unsigned channels, count, rejected, overflow;
    int error, link_error;
    bool attached, busy, powered, power_busy;
    int power_error;
    unsigned plan_reads_during_scan;
};
// Asynchronous. Only the local Wi-Fi service should fetch individual entries.
int t733_station_power(bool on);
int t733_scan_passive(void);
int t733_scan_channels(uint64_t generation,struct hakios_sta_channel *out,unsigned capacity,unsigned *count);
typedef void (*t733_station_listener)(unsigned event,int status);
void t733_station_listen(t733_station_listener fn);
struct t733_scan_info t733_scan_status(void);
int t733_scan_result(uint64_t generation,unsigned index,struct hakios_sta_bss *out);

// Local UI only. Requests select one result of a completed scan. No
// persistence, serial command, file input or automatic association.
struct t733_join_info {
    uint64_t sequence;
    unsigned index;
    int security;
    int error;
    bool joining, joined, leaving, cancel_requested;
};
// Retrieve scan and link from one lock acquisition for IOCTL replies.
void t733_station_snapshot(struct t733_scan_info *scan,struct t733_join_info *link);
// Caller holds lx_os_lock. The CDC reader also copies the queue counters
// before releasing this lock, in the same lock order as confirmation.
void t733_station_snapshot_locked(struct t733_scan_info *scan,struct t733_join_info *link);
int t733_join_local(uint64_t generation,unsigned index,const struct hakios_sta_join *selection);
// SET 20 can name an ESS without specifying a BSSID. Limit selection to
// this generation's delivered prefix and queue exactly one concrete BSS.
struct t733_choices {unsigned matched,eligible,restricted;};
int t733_join_reported(uint64_t generation,unsigned reported,const struct hakios_sta_join *selection,
                       struct t733_choices *choices);
// Called by the radio after DS channel resolution and before configuring the vif.
int lx_os_join_channel_allowed(const struct hakios_sta_join *request,const uint8_t *address,unsigned frequency,
                               unsigned capability,const uint8_t *elements,unsigned length);
// During a join, request cancellation. The station worker remains the
// sole owner of radio operations and the pending credentials until done.
int t733_leave_local(void);
// Concurrent readers supply distinct output buffers. Recheck the observed
// scan and join identities after reading the current association. The
// radio state callback may run on any thread and must not sleep.
int t733_station_current(uint64_t generation,uint64_t sequence,struct hakios_sta_state *out);
struct t733_join_info t733_join_status(void);
#ifdef __cplusplus
}
#endif

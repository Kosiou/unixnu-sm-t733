// Include only in the T733 USB owner, with the post-handoff board check.
// No raw addresses or table contents leave the driver. No writable mapping
// is handed to WLAN by this observer.
#pragma once
#include "UsbRouteAudit.h"
extern int t733_cable_inputs(void);
static unsigned t733_bank_idle(void)
{
    // Only inspect the single unreferenced context after proving all 77 routes.
    const unsigned cb = (128 + T733_WLAN_BANK) * 4096;
    bool once = true;
    int result = t733_audit_once(&once);
    if (result) return result < 0 ? 11 : (unsigned)result;
    for (unsigned i = 0; i < 2; ++i) {
        if (read_reg(u.smmu, cb) & 1) return 4;
        if (read_reg(u.smmu, cb + 0x7f4) & 1) return 5;
        if (read_reg(u.smmu, cb + 0x58) & 0xc00001feu) return 6;
        for (unsigned off = 0x20; off < 0x30; off += 4)
            if (read_reg(u.smmu, cb + off)) return 7;
    }
    return t733_usb_routes();
}
struct t733_observations {
    unsigned samples;
    int cable;
    uint64_t last;
};
static int t733_board_check(bool *pending, struct t733_observations *o, uint64_t now)
{
    if (!*pending || panicking || !ready || !u.dtr || !u.configured ||
        u.failed || u.reconnect || return_pending) return -1;
    if (o->samples && now >= o->last && now - o->last < 100000000) return -1;
    *pending = false;
    if (now < o->last) return 8;
    unsigned result = t733_bank_idle();
    if (result) return (int)result;
    int v = t733_cable_inputs();
    if (v < 0 || v > 3) return 9;
    if (o->samples && o->cable != v) return 10;
    o->last = now;
    o->cable = v;
    if (++o->samples == 3) return 0;
    *pending = true;
    return -1;
}

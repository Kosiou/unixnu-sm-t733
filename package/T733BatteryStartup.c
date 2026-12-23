// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <kern/startup.h>

#if __has_include("T733Adc7Info.h")
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/proc.h>
#include <sys/ubc.h>
#include <sys/codesign.h>

// Used only for fixed, aggregate observation counts. Never return a name
// or alter access to a registry entry based on the caller.
unsigned t733_battery_client(void);
unsigned t733_battery_client(void)
{
    proc_t p = current_proc();
    if (!p || !csproc_get_platform_binary(p)) return 0;
    const char *id = cs_identity_get(p);
    if (!id) return 0;
    if (!strcmp(id, "com.apple.powerd")) return 1;
    if (!strcmp(id, "com.apple.thermalmonitord")) return 2;
    return 0;
}
#endif

extern void t733_battery_start(void);

static void start_battery(const void *argument)
{
    (void)argument;
    t733_battery_start();
}

STARTUP_ARG(EARLY_BOOT, STARTUP_RANK_LAST, start_battery, 0);

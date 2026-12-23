#include <kern/startup.h>
extern void t733_wpss_start(void);
static void start_wpss(const void *arg) {
    (void)arg;
    t733_wpss_start();
}
STARTUP_ARG(EARLY_BOOT, STARTUP_RANK_LAST, start_wpss, 0);

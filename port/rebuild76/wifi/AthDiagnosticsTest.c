#include "AthDiagnostics.h"
#include <sys/hakios.lx.h>
#include <assert.h>
#include <pthread.h>
#include <stddef.h>
static void *submit(void *arg){
    for(unsigned i=0;i<10000;++i){
        lx_os_print("random ESSID %s %p");
        lx_os_tell("lx: the firmware is asked for mode 0 (0: mission, 4: off, 7: calibration)");
        lx_os_tell("lx: the firmware is asked for mode 01 (");
        lx_os_tell("lx: wifi_irq: not available");
    }
    return arg;
}
int main(void){
    pthread_t a,b;
    lx_os_tell(NULL);
    lx_os_print(NULL);
    lx_os_tell("lx: the chip's register reached");
    assert(!pthread_create(&a,NULL,submit,NULL) && !pthread_create(&b,NULL,submit,NULL));
    assert(!pthread_join(a,NULL) && !pthread_join(b,NULL));
    struct t733_ath_counters s=t733_ath_diagnostics();
    assert(s.count[T733_ATH_DEBUG]==20000 && s.count[T733_ATH_NOTICE]==60001);
    assert(s.count[T733_ATH_MODE_NORMAL_REQUEST]==20000 && !s.count[T733_ATH_MODE_OFF_REQUEST]);
    assert(s.count[T733_ATH_MMIO_DENIED]==1 && s.count[T733_ATH_IRQ_FAILED]==20000);
    lx_os_tell("lx: the chip's 0 is reached for which no window shows: NOT DONE");
    lx_os_tell("lx: the chip's 0 is reached for after the bus was stopped: NOT DONE");
    lx_os_tell("lx: the chip's 0 is reached for while the firmware is not in mission mode: NOT DONE");
    lx_os_tell("ath11k WARNS: issue");
    lx_os_tell("ath11k ERROR: some unclassified report");
    assert(t733_ath_diagnostics().first_step==0);
    lx_os_tell("ath11k ERROR: failed to connect to HTC: -5");
    lx_os_tell("ath11k ERROR: failed to start HIF: -2");
    s=t733_ath_diagnostics();
    assert(s.count[T733_ATH_MMIO_DENIED]==4 && s.count[T733_ATH_MMIO_UNKNOWN]==1);
    assert(s.count[T733_ATH_MMIO_CLOSED]==1 && s.count[T733_ATH_MMIO_EARLY]==1);
    assert(s.first_step==T733_START_HTC && s.count[T733_ATH_ERROR]==3 && s.count[T733_ATH_WARN]==1);
    lx_os_tell("lx: AUTHENTICATION: NO ANSWER from the access point");
    lx_os_tell("lx: AUTHENTICATION: THE ACCESS POINT REFUSES (status 1)");
    lx_os_tell("lx: THE ACCESS POINT DISASSOCIATES US, reason 1");
    lx_os_tell("lx: THE ACCESS POINT DEAUTHENTICATES US, reason 2");
    lx_os_tell("noise lx: THE NETWORK IS JOINED: frames can pass");
    s=t733_ath_diagnostics();
    assert(s.count[T733_ATH_AUTH_TIMEOUT]==1 && s.count[T733_ATH_AUTH_REFUSED]==1);
    assert(s.count[T733_ATH_DISCONNECT]==2 && !s.count[T733_ATH_AUTHORIZED]);
}

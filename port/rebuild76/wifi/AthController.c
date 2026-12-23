#include "AthController.h"
#include "AthReturn.h"
#include "AthRegistry.h"
#include "AthTransport.h"
#include "AthStation.h"
#include "AthNet.h"
#include "AthIrq.h"
#include "AthDma.h"
#include "AthRegisters.h"
#include <sys/hakios.lx.h>
#include <sys/errno.h>
static struct t733_driver_status status;
static bool ending;
bool t733_driver_ending(void){return __atomic_load_n(&ending,__ATOMIC_ACQUIRE);}
struct t733_driver_status t733_driver_status(void){
    lx_os_lock();
    struct t733_driver_status result=status;
    lx_os_unlock();
    return result;
}
void t733_driver_stop(int error){
    lx_os_lock();
    if(status.phase!=T733_UNUSED && status.phase!=T733_RETURNED){
        if(error && !status.error)status.error=error;
        status.requested=true;
        __atomic_store_n(&ending,true,__ATOMIC_RELEASE);
        lx_os_wakeup(&status);
    }
    lx_os_unlock();
}
static void update(enum t733_driver_phase phase,int error){
    lx_os_lock();
    if(error && !status.error)status.error=error;
    status.phase=phase;
    lx_os_wakeup(&status);
    lx_os_unlock();
}
static int initial_scan(void){
    if(t733_driver_ending())return ECANCELED;
    struct t733_scan_info scan=t733_scan_status();
    if(!scan.attached || scan.busy)return scan.error?scan.error:ENXIO;
    update(T733_SCANNING,0);
    int error=t733_scan_passive();
    if(error)return error;
    uint64_t start=lx_os_nanoseconds();
    do{
        scan=t733_scan_status();
        if(!scan.attached || scan.link_error)return scan.link_error?scan.link_error:ENXIO;
        if(scan.generation==0 || t733_driver_ending())return ECANCELED;
        if(!scan.busy)break;
        if(lx_os_nanoseconds()-start>=45000000000ULL)return ETIMEDOUT;
        lx_os_lock();
        if(!status.requested)lx_os_sleep(&status,10000000ULL);
        lx_os_unlock();
    }while(true);
    if(scan.error || !scan.channels)return scan.error?scan.error:EPROTO;
    lx_os_lock();
    status.channels=scan.channels;
    status.stations=scan.count;
    lx_os_unlock();
    return 0;
}
static void driver(void *arg){
    (void)arg;
    int error=t733_driver_ending()?ECANCELED:lx_start();
    if(!error)error=initial_scan();
    if(!error && !t733_driver_ending()){
        unsigned char mac[6];
        if(!t733_net_status().offered || !lx_os_radio_address(mac))error=ENXIO;
        else error=t733_registry_start(mac);
    }
    if(!error){
        lx_os_lock();
        bool publish=!status.requested;
        if(publish)status.phase=T733_PUBLISHING;
        lx_os_unlock();
        // No driver lock across BSD attachment or either IOKit match.
        // Allow GET during attachment, but keep SET gated until serving.
        if(publish && !t733_driver_ending())error=t733_net_attach();
        if(publish && !error && !t733_driver_ending())t733_registry_publish();
    }
    if(error)t733_driver_stop(error);
    else{
        lx_os_lock();
        if(!status.requested)status.phase=T733_SERVING;
        while(!status.requested)lx_os_sleep(&status,0);
        lx_os_unlock();
    }
    update(T733_STOPPING,0);
    int registry=t733_registry_stop();
    if(registry)t733_driver_stop(registry);
    t733_net_stop();
    // lx_stop waits for any scan, leaves the network and requests mode
    // OFF via QMI. Do not block the GLINK worker or hold lx_os_lock here.
    lx_stop();
    int irq=t733_irq_stop();
    if(!t733_regs_revoke())irq=EBUSY;
    hakios_qmi_set_transport(NULL);
    lx_os_lock();
    status.irqStopped=!irq;
    lx_os_unlock();
    update(T733_RETURNED,irq);
}
int t733_driver_start(void){
    if(!t733_radio_owned() || !t733_dma_ready() || lx_os_rproc_boot() || lx_os_option("wifi_lx")!=2 ||
       !lx_os_option("wifi_station") || lx_os_option("wifi_join") ||
       (lx_os_option("wifi_irq") && !t733_irq_ready()))return ENXIO;
    lx_os_lock();
    if(status.phase!=T733_UNUSED){lx_os_unlock();return EBUSY;}
    status.phase=T733_STARTING;
    lx_os_unlock();
    hakios_qmi_set_transport(t733_wlfw_ops());
    int rc=lx_os_thread("T733 ath11k",driver,NULL);
    if(rc){
        hakios_qmi_set_transport(NULL);
        // lx_os_thread only fails before the worker exists. Distinguish
        // this case from a running driver's asynchronous shutdown error.
        lx_os_lock();
        status.launchFailed=true;
        lx_os_unlock();
        t733_driver_stop(rc);
        update(T733_RETURNED,rc);
    }
    return rc;
}

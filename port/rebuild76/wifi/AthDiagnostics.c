#include "AthDiagnostics.h"
#include <sys/hakios.lx.h>
#include <string.h>

// Driver strings may describe nearby stations, frames or connection data.
// Reduce them to known counters before crossing into XNU. Do not retain,
// format, forward or print the original. These are hints, never readiness.
static struct t733_ath_counters counts;
static void add(enum t733_ath_event e){
    __atomic_fetch_add(&counts.count[e],1,__ATOMIC_RELAXED);
}
void lx_os_tx_feedback(int completed,int acked,int no_ack){
    if(!completed)add(T733_ATH_TX_FREED);
    else if(no_ack)add(T733_ATH_TX_NO_ACK);
    else if(acked)add(T733_ATH_TX_ACKED);
    else add(T733_ATH_TX_UNCONFIRMED);
}
struct t733_ath_counters t733_ath_diagnostics(void){
    struct t733_ath_counters copy;
    for(unsigned i=0;i<T733_ATH_EVENTS;++i)
        copy.count[i]=__atomic_load_n(&counts.count[i],__ATOMIC_RELAXED);
    copy.first_step=__atomic_load_n(&counts.first_step,__ATOMIC_RELAXED);
    return copy;
}
void lx_os_print(const char *text){
    if(text)add(T733_ATH_DEBUG);
}
#define PREFIX(s) (!strncmp(text,s,sizeof(s)-1))
// Only match the known refusal reasons immediately after a register field.
static int refused_for(const char *text,const char *reason){
    const char *p=text+sizeof("lx: the chip's ")-1;
    for(unsigned i=0;i<10 && *p && *p!=' ';++i)++p;
    const char field[]=" is reached for ";
    return !strncmp(p,field,sizeof(field)-1) && !strncmp(p+sizeof(field)-1,reason,strlen(reason));
}
void lx_os_tell(const char *text){
    if(!text)return;
    add(T733_ATH_NOTICE);
    if(PREFIX("lx: the firmware is asked for mode 0 ("))add(T733_ATH_MODE_NORMAL_REQUEST);
    else if(PREFIX("lx: the firmware is asked for mode 4 ("))add(T733_ATH_MODE_OFF_REQUEST);
    else if(PREFIX("lx: the rings are set up and the copy engines have their buffers:"))add(T733_ATH_BUS_STARTED);
    else if(PREFIX("lx: the driver's start fails:") ||
            PREFIX("lx: the driver does not get as far as its exchange with the firmware:"))add(T733_ATH_DRIVER_FAILED);
    else if(PREFIX("lx: wifi_irq:"))add(T733_ATH_IRQ_FAILED);
    else if(PREFIX("lx: the channel is taken, "))add(T733_ATH_CHANNEL);
    else if(PREFIX("lx: the channel setup failed: "))add(T733_ATH_CHANNEL_FAILED);
    else if(PREFIX("lx: AUTHENTICATION: the access point accepts ("))add(T733_ATH_AUTH_OK);
    else if(PREFIX("lx: AUTHENTICATION: THE ACCESS POINT REFUSES ("))add(T733_ATH_AUTH_REFUSED);
    else if(PREFIX("lx: AUTHENTICATION: NO ANSWER "))add(T733_ATH_AUTH_TIMEOUT);
    else if(PREFIX("lx: ASSOCIATION: THE ACCESS POINT ACCEPTS ("))add(T733_ATH_ASSOC_OK);
    else if(PREFIX("lx: ASSOCIATION: THE ACCESS POINT REFUSES ("))add(T733_ATH_ASSOC_REFUSED);
    else if(PREFIX("lx: ASSOCIATION: NO ANSWER "))add(T733_ATH_ASSOC_TIMEOUT);
    else if(PREFIX("lx: THE NETWORK IS JOINED: frames can pass"))add(T733_ATH_AUTHORIZED);
    else if(PREFIX("lx: associated beacon miss\n"))add(T733_ATH_BEACON_MISS);
    else if(PREFIX("lx: associated beacon timeout\n"))add(T733_ATH_BEACON_TIMEOUT);
    else if(PREFIX("lx: THE ACCESS POINT DEAUTHENTICATES US, ") ||
            PREFIX("lx: THE ACCESS POINT DISASSOCIATES US, "))add(T733_ATH_DISCONNECT);
    else if(PREFIX("lx: the chip's ")){
        add(T733_ATH_MMIO_DENIED);
        if(refused_for(text,"which no window shows: NOT DONE"))add(T733_ATH_MMIO_UNKNOWN);
        else if(refused_for(text,"after the bus was stopped: NOT DONE"))add(T733_ATH_MMIO_CLOSED);
        else if(refused_for(text,"while the firmware is not in mission mode: NOT DONE"))add(T733_ATH_MMIO_EARLY);
    }else if(PREFIX("ath11k WARNS: "))add(T733_ATH_WARN);
    else if(PREFIX("ath11k ERROR: ")){
        add(T733_ATH_ERROR);
        unsigned step=T733_START_NONE,empty=0;
        if(PREFIX("ath11k ERROR: failed to connect to HTC:"))step=T733_START_HTC;
        else if(PREFIX("ath11k ERROR: failed to connect to HTT:"))step=T733_START_HTT;
        else if(PREFIX("ath11k ERROR: failed to connect wmi:"))step=T733_START_WMI;
        else if(PREFIX("ath11k ERROR: failed to start HTC:"))step=T733_START_HTC_START;
        else if(PREFIX("ath11k ERROR: failed to receive wmi service ready event:"))step=T733_START_SERVICE;
        else if(PREFIX("ath11k ERROR: failed to initialize reo destination rings:"))step=T733_START_REO;
        else if(PREFIX("ath11k ERROR: failed to send wmi init cmd:"))step=T733_START_INIT;
        else if(PREFIX("ath11k ERROR: failed to receive wmi unified ready event:"))step=T733_START_UNIFIED;
        else if(PREFIX("ath11k ERROR: failed to send htt version request message:"))step=T733_START_VERSION;
        else if(PREFIX("ath11k ERROR: failed register the radio with mac80211:"))step=T733_START_MAC;
        else if(PREFIX("ath11k ERROR: failed to start HIF:"))step=T733_START_HIF;
        if(step)__atomic_compare_exchange_n(&counts.first_step,&empty,step,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED);
    }
}

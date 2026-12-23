// No DMA handoff. The worker runs after controller_owner has been released.
#pragma once
#include "UsbWlanOwners.h"
struct t733_late {
    struct t733_owners owners;
    uint64_t since,checked;
};
static int t733_late_check(bool *pending,struct t733_late *l,uint64_t now){
    if(!*pending || panicking || !ready || !u.dtr || !u.configured ||
       u.failed || u.reconnect || return_pending)return -1;
    if(!l->since)l->since=now;
    if(now<l->checked || now<l->since || now-l->since>180000000000ULL){
        *pending=false;
        return 16;
    }
    if(l->checked && now-l->checked<100000000)return -1;
    l->checked=now;
    *pending=false;
    if(!wlan_stream_ready)return 17;
    unsigned err=t733_usb_routes();
    if(err)return (int)err;
    if(!(read_reg(u.smmu,0x84000)&1)){
        if(l->owners.scan.samples)return 18;
        *pending=true;
        return -1;
    }
    *pending=true;
    int rc=t733_owners_check(pending,&l->owners,now);
    if(rc)return rc;
    if(l->owners.enabled!=16 || !l->owners.display)return 19;
    if(!wlan_publish((volatile uint8_t *)u.smmu,board.smmu,board.smmu_size,
                     6,9,board.stream,board.protected_bank))return 20;
    return 0;
}
#ifndef T733_LATE_HOST
extern unsigned t733_dma_dry(void);
static void t733_dry_worker(void *arg __unused, wait_result_t result __unused){
    struct t733_wlan_window window={0};
    unsigned code=21;
    if(!panicking && !get_system_inshutdown() && t733_wlan_take_window(&window) &&
       window.mapping==(volatile uint8_t *)u.smmu && window.owned && window.owned()){
        code=t733_dma_dry();
        if(!window.owned())code=22;
    }
    if(!panicking)printf("T733 WPSS26 dma=%u\n",code);
    thread_terminate(current_thread());
}
static void t733_dry_launch(void){
    thread_t worker;
    if(!return_pending && !return_used && !get_system_inshutdown() &&
       kernel_thread_start(t733_dry_worker,NULL,&worker)==KERN_SUCCESS)
        thread_deallocate(worker);
    else
        printf("T733 WPSS26 dma=23\n");
}
#endif

#pragma once
#define T733_LATE_HOST
#include "UsbWlanLate.h"
#undef T733_LATE_HOST
extern unsigned t733_bank_cycle(unsigned *);
static unsigned bank_busy;
static void t733_cycle_worker(void *arg __unused,wait_result_t result __unused){
    unsigned detail=0,code=30;
    if(!panicking && !get_system_inshutdown())code=t733_bank_cycle(&detail);
    __atomic_store_n(&bank_busy,0,__ATOMIC_RELEASE);
    if(!panicking)printf("T733 WPSS28 bank=%u detail=%u\n",code,detail);
    thread_terminate(current_thread());
}
static void t733_cycle_launch(const struct t733_owners *s){
    thread_t worker;
    if(s->scan.samples==3 && s->enabled==16 && s->display==1 &&
       s->layout==312076 && s->shape==10066329 && !s->scan.first.cable &&
       !return_pending && !return_used && !panicking && !get_system_inshutdown()){
        __atomic_store_n(&bank_busy,1,__ATOMIC_RELEASE);
        if(kernel_thread_start(t733_cycle_worker,NULL,&worker)==KERN_SUCCESS){
            thread_deallocate(worker);
            return;
        }
        __atomic_store_n(&bank_busy,0,__ATOMIC_RELEASE);
    }
    printf("T733 WPSS28 bank=31 detail=0\n");
}

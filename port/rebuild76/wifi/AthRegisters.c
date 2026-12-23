#include "AthRegisters.h"
#include "AthDma.h"
#include <sys/hakios.lx.h>
#include <string.h>
#ifdef KERNEL
#include <kern/thread.h>
#include <machine/machine_routines.h>
#include <vm/pmap.h>
#include <vm/memory_types.h>
// 76b arm/machine_routines.h exposes this symbol only to Mach and PExpert.
extern vm_offset_t ml_io_map_unmappable(vm_offset_t,vm_size_t,uint32_t);
#endif
enum { bar=0x61e00000, span=0x200000 };
static void *window;
enum phase { Empty, Checking, Confirmed, Mapping, Available, Revoked };
static unsigned phase;
static bool transition(unsigned old,unsigned next){
    return __atomic_compare_exchange_n(&phase,&old,next,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}
static bool live(void){
    return t733_dma_ready() && !lx_os_rproc_boot() && !lx_os_option("wifi_ending");
}
#ifdef KERNEL
static void *map_window(void){
    if(pmap_has_managed_page(atop_64(bar),atop_64(bar+span-1)))return NULL;
    return (void *)ml_io_map_unmappable(bar,span,VM_WIMG_IO);
}
#else
extern void *map_window(void);
#endif
bool t733_regs_activate(uint64_t base,unsigned length,bool init_done,bool configured,
                        const uint8_t *q,size_t n,const uint8_t *r,size_t m){
    // Samsung WLFW mode 0, optional hw_debug explicitly off. Response
    // must contain exactly the QMI success TLV for this transaction.
    static const uint8_t mode[]={1,4,0,0,0,0,0};
    static const uint8_t debug_off[]={16,1,0,0};
    static const uint8_t success[]={0x22,0,7,0,2,4,0,0,0,0,0};
    if(!transition(Empty,Checking))return false;
    if(base!=bar || length!=span || !init_done || !configured || !live() || !q || !r ||
       (n!=14 && n!=18) || m!=14 || q[0]!=0 || q[3]!=0x22 || q[4] || q[5]!=n-7 || q[6] ||
       memcmp(q+7,mode,sizeof(mode)) || (n==18 && memcmp(q+14,debug_off,sizeof(debug_off))) ||
       r[0]!=2 || q[1]!=r[1] || q[2]!=r[2] || memcmp(r+3,success,sizeof(success)))return false;
    // The raw packet is not enough to map. The driver must also have
    // completed qmi_txn_wait() for this response before requesting the VA.
    return transition(Checking,Confirmed);
}
void *lx_os_map_registers(unsigned long long physical,unsigned long size){
    if(physical!=bar || size!=span || !live())return NULL;
    if(transition(Confirmed,Mapping)){
        void *ptr=map_window();
        __atomic_store_n(&window,ptr,__ATOMIC_RELEASE);
        if(!ptr || !live() || !transition(Mapping,Available)){
            t733_regs_revoke();
            return NULL;
        }
    }
    if(__atomic_load_n(&phase,__ATOMIC_ACQUIRE)!=Available)return NULL;
    return __atomic_load_n(&window,__ATOMIC_ACQUIRE);
}
// The high bit is a permanent close. An in-flight count in the same
// atomic word makes close and acquire mutually ordered even on ARM64.
enum { Closed=1u<<31, CountMask=Closed-1 };
static unsigned accesses;
bool lx_os_regs_begin(const void *base,unsigned offset){
    if(!base || (offset&3u) || offset>=3u*0x80000u)return false;
    unsigned n=__atomic_load_n(&accesses,__ATOMIC_ACQUIRE);
    do{
        if(n>=CountMask)return false;
    }while(!__atomic_compare_exchange_n(&accesses,&n,n+1,true,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE));
    // Normal teardown still needs the device while quiescing the rings.
    // wifi_ending forbids new mappings but does not by itself revoke this one.
    if(__atomic_load_n(&phase,__ATOMIC_ACQUIRE)==Available &&
       __atomic_load_n(&window,__ATOMIC_ACQUIRE)==base && t733_dma_ready())return true;
    lx_os_regs_end();
    return false;
}
void lx_os_regs_end(void){
#if defined(__aarch64__)
    __asm__ volatile("dsb sy":::"memory");
#endif
    __atomic_fetch_sub(&accesses,1,__ATOMIC_RELEASE);
}
bool t733_regs_revoke(void){
    unsigned prior=__atomic_fetch_or(&accesses,Closed,__ATOMIC_ACQ_REL);
    __atomic_store_n(&phase,Revoked,__ATOMIC_RELEASE);
    __atomic_store_n(&window,NULL,__ATOMIC_RELEASE);
    return !(prior&CountMask);
}

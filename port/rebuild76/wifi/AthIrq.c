#include "AthIrq.h"
#include <sys/hakios.lx.h>
#include <sys/errno.h>
#include <string.h>
#ifdef KERNEL
#include <kern/locks.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <kern/clock.h>
static LCK_GRP_DECLARE(group,"T733 WiFi interrupts");
static LCK_MTX_DECLARE(gate,&group);
static void lock(void){lck_mtx_lock(&gate);}
static void unlock(void){lck_mtx_unlock(&gate);}
static void wake(void){thread_wakeup((event_t)&gate);}
static void sleep_locked(void){
    uint64_t deadline;
    clock_interval_to_deadline(10,NSEC_PER_MSEC,&deadline);
    lck_mtx_sleep_deadline(&gate,LCK_SLEEP_DEFAULT,(event_t)&gate,THREAD_UNINT,deadline);
}
#else
#include <pthread.h>
#include <time.h>
static pthread_mutex_t gate=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv=PTHREAD_COND_INITIALIZER;
static void lock(void){pthread_mutex_lock(&gate);}
static void unlock(void){pthread_mutex_unlock(&gate);}
static void wake(void){pthread_cond_broadcast(&cv);}
static void sleep_locked(void){
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME,&ts);
    ts.tv_nsec+=10000000;
    if(ts.tv_nsec>=1000000000){ts.tv_nsec-=1000000000;ts.tv_sec++;}
    pthread_cond_timedwait(&cv,&gate,&ts);
}
#endif
enum { vectors=28, first=800 };
struct binding { void (*fn)(void *); void *arg; uint64_t count; };
static struct binding table[vectors];
static struct t733_irq_lease lease;
static unsigned enabled,pending,fault,in_isr;
static bool started,online,running,draining;
static unsigned executing=vectors;
static void *owner;
static bool ok(void){return online && !draining && !__atomic_load_n(&fault,__ATOMIC_ACQUIRE);}
static void fail(void){__atomic_store_n(&fault,1,__ATOMIC_RELEASE);}
bool t733_irq_ready(void){lock();bool ready=ok();unlock();return ready;}
bool t733_irq_unused(void){
    lock();
    bool unused=!started && !online && !running && !owner && !draining && executing==vectors &&
                !__atomic_load_n(&enabled,__ATOMIC_SEQ_CST) &&
                !__atomic_load_n(&pending,__ATOMIC_ACQUIRE) &&
                !__atomic_load_n(&fault,__ATOMIC_ACQUIRE) &&
                !__atomic_load_n(&in_isr,__ATOMIC_SEQ_CST);
    for(unsigned i=0;unused && i<vectors;++i)
        unused=!table[i].fn && !table[i].arg && !__atomic_load_n(&table[i].count,__ATOMIC_RELAXED);
    unlock();
    return unused;
}
// Interrupt context. Argument is the zero-based index encoded as uintptr_t.
// Callback and context are touched only on the worker, never here.
void t733_irq_signal(void *arg){
    uintptr_t i=(uintptr_t)arg;
    if(i>=vectors)return;
    unsigned bit=1u<<i;
    __atomic_fetch_add(&in_isr,1,__ATOMIC_SEQ_CST);
    if(!(__atomic_fetch_and(&enabled,~bit,__ATOMIC_SEQ_CST)&bit)){
        __atomic_fetch_sub(&in_isr,1,__ATOMIC_SEQ_CST);
        return;
    }
    if(lease.mask(first+(unsigned)i))fail();
    __atomic_fetch_add(&table[i].count,1,__ATOMIC_RELAXED);
    __atomic_fetch_or(&pending,bit,__ATOMIC_RELEASE);
    __atomic_fetch_sub(&in_isr,1,__ATOMIC_SEQ_CST);
    wake();
}
static void worker(void *arg){
    (void)arg;
    lock();
    owner=lx_os_thread_self();
    while(online){
        unsigned bits=__atomic_load_n(&pending,__ATOMIC_ACQUIRE);
        if(!bits || !ok()){sleep_locked();continue;}
        unsigned i=(unsigned)__builtin_ctz(bits);
        __atomic_fetch_and(&pending,~(1u<<i),__ATOMIC_ACQ_REL);
        void (*fn)(void *)=table[i].fn;
        if(!fn)continue;
        void *ctx=table[i].arg;
        executing=i;
        unlock();
        fn(ctx);
        lock();
        executing=vectors;
        wake();
    }
    running=false;
    owner=NULL;
    wake();
    unlock();
}
int t733_irq_start(const struct t733_irq_lease *l){
    if(!l || l->msi!=0x17a10040 || l->first!=first || l->count!=vectors ||
       !l->mask || !l->unmask)return EINVAL;
    lock();
    if(started){unlock();return EBUSY;}
    started=true;
    lease=*l;
    running=online=true;
    unlock();
    int rc=lx_os_thread("T733 WiFi IRQ",worker,NULL);
    if(rc){lock();running=online=false;wake();unlock();}
    return rc;
}
int lx_os_irq_msi(unsigned long long *address,unsigned *data){
    if(!address || !data)return 0;
    lock();
    bool ready=ok();
    *address=ready?lease.msi:0;
    *data=ready?lease.first:0;
    unlock();
    return ready;
}
int lx_os_irq_attach(unsigned v,void (*fn)(void *),void *arg){
    if(v>=vectors || !fn)return EINVAL;
    lock();
    int rc=!ok()?ENXIO:table[v].fn?EBUSY:0;
    if(!rc){table[v].fn=fn;table[v].arg=arg;}
    unlock();
    return rc;
}
void lx_os_irq_enable(unsigned v){
    if(v>=vectors)return;
    lock();
    unsigned bit=1u<<v;
    if(ok() && table[v].fn && !(__atomic_load_n(&pending,__ATOMIC_ACQUIRE)&bit) &&
       !(__atomic_fetch_or(&enabled,bit,__ATOMIC_ACQ_REL)&bit)){
        if(lease.unmask(first+v)){
            __atomic_fetch_and(&enabled,~bit,__ATOMIC_ACQ_REL);
            (void)lease.mask(first+v);
            fail();
        }
    }
    unlock();
}
unsigned long long lx_os_irq_count(unsigned v){
    return v<vectors?__atomic_load_n(&table[v].count,__ATOMIC_RELAXED):0;
}
static void drain(bool end){
    lock();
    if(!online){unlock();return;}
    draining=true;
    if(end)online=false;
    __atomic_store_n(&enabled,0,__ATOMIC_SEQ_CST);
    while(__atomic_load_n(&in_isr,__ATOMIC_SEQ_CST))sleep_locked();
    for(unsigned v=0;v<vectors;++v){
        if(table[v].fn && lease.mask(first+v))fail();
    }
    wake();
    while(executing!=vectors && owner!=lx_os_thread_self())sleep_locked();
    __atomic_store_n(&pending,0,__ATOMIC_RELEASE);
    for(unsigned v=0;v<vectors;++v){table[v].fn=NULL;table[v].arg=NULL;}
    draining=false;
    if(end)while(running)sleep_locked();
    unlock();
}
void lx_os_irq_detach_all(void){drain(false);}
int t733_irq_stop(void){
    lock();
    bool self=owner && owner==lx_os_thread_self();
    unlock();
    if(self)return EDEADLK;
    drain(true);
    return __atomic_load_n(&fault,__ATOMIC_ACQUIRE)?EIO:0;
}

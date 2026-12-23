#include "AthIrq.h"
#include <sys/hakios.lx.h>
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>
static pthread_t worker;
static void (*entry)(void *);
static void *run(void *arg){entry(arg);return NULL;}
static _Thread_local int id;
void *lx_os_thread_self(void){return &id;}
int lx_os_thread(const char *name,void (*fn)(void *),void *arg){
    assert(name && fn);
    entry=fn;
    return pthread_create(&worker,NULL,run,arg);
}
static atomic_uint lines,calls,entered;
static atomic_bool hold,fail;
static int mask(uint32_t i){
    assert(i>=800 && i<828);
    lines&=~(1u<<(i-800));
    return fail?EIO:0;
}
static int unmask(uint32_t i){
    assert(i>=800 && i<828);
    lines|=1u<<(i-800);
    return 0;
}
static void handle(void *arg){
    unsigned n=(unsigned)(uintptr_t)arg;
    assert(!(lines&(1u<<n)) && t733_irq_stop()==EDEADLK);
    ++entered;
    while(hold)usleep(100);
    lx_os_irq_enable(n);
    ++calls;
}
static void *detach(void *arg){lx_os_irq_detach_all();return arg;}
int main(void){
    alarm(10);
    struct t733_irq_lease l={0x17a10040,800,16,mask,unmask};
    unsigned long long addr=1;
    unsigned first=1;
    assert(!lx_os_irq_msi(&addr,&first) && !addr && !first);
    assert(t733_irq_start(&l)==EINVAL);
    l.count=28;
    assert(!t733_irq_start(&l) && t733_irq_start(&l)==EBUSY);
    assert(lx_os_irq_msi(&addr,&first) && addr==l.msi && first==800);
    assert(lx_os_irq_attach(28,handle,NULL)==EINVAL);
    for(uintptr_t n=0;n<28;n++){
        assert(!lx_os_irq_attach(n,handle,(void *)n));
        assert(lx_os_irq_attach(n,handle,NULL)==EBUSY);
        lx_os_irq_enable(n);
        t733_irq_signal((void *)n);
    }
    while(calls!=28)usleep(200);
    assert(lines==0xfffffff);
    for(unsigned i=0;i<28;++i)assert(lx_os_irq_count(i)==1);
    hold=true;
    t733_irq_signal(NULL);
    t733_irq_signal(NULL);
    while(entered!=29)usleep(100);
    pthread_t other;
    assert(!pthread_create(&other,NULL,detach,NULL));
    while(lines)usleep(100);
    hold=false;
    assert(!pthread_join(other,NULL));
    assert(calls==29 && lx_os_irq_count(0)==2 && !lines);
    t733_irq_signal(NULL);
    assert(!lx_os_irq_attach(0,handle,NULL));
    lx_os_irq_enable(0);
    fail=true;
    t733_irq_signal(NULL);
    assert(!t733_irq_ready() && t733_irq_stop()==EIO);
    assert(!pthread_join(worker,NULL) && !lines && calls==29);
}

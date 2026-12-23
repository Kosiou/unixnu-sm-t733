#include "AthRegisters.c"
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
static bool mapped,up=true,ending,dma=true;
bool t733_dma_ready(void){return dma;}
int lx_os_rproc_boot(void){return !up;}
unsigned lx_os_option(const char *name){assert(!strcmp(name,"wifi_ending"));return ending;}
void *map_window(void){mapped=true;return &mapped;}
static void reset_simulation(void){window=NULL;phase=Empty;accesses=0;mapped=false;}
// Artificially reset private state only while all readers are parked.
enum { workers=4, rounds=4096 };
static pthread_barrier_t gate;
static atomic_uint held;
static void rendezvous(void){
    int rc=pthread_barrier_wait(&gate);
    assert(!rc || rc==PTHREAD_BARRIER_SERIAL_THREAD);
}
static void *reader(void *arg){
    (void)arg;
    for(unsigned i=0;i<rounds;++i){
        rendezvous();
        bool entered=lx_os_regs_begin(&mapped,0x100);
        if(entered)++held;
        rendezvous();
        assert(!lx_os_regs_begin(&mapped,0));
        rendezvous();
        if(entered)lx_os_regs_end();
        rendezvous();
    }
    return NULL;
}
static void concurrent_close(void){
    pthread_t t[workers];
    assert(!pthread_barrier_init(&gate,NULL,workers+1));
    for(unsigned j=0;j<workers;++j)assert(!pthread_create(t+j,NULL,reader,NULL));
    for(unsigned i=0;i<rounds;++i){
        reset_simulation();
        phase=Available;window=&mapped;held=0;
        rendezvous();
        bool clear=t733_regs_revoke();
        rendezvous();
        // A failed begin can transiently be counted. A successful begin
        // must always prevent revocation from claiming safe shutdown.
        assert(!clear || !held);
        assert(t733_regs_revoke()==!held);
        rendezvous();
        rendezvous();
        assert(t733_regs_revoke() && accesses==Closed && !window);
    }
    for(unsigned j=0;j<workers;++j)assert(!pthread_join(t[j],NULL));
    assert(!pthread_barrier_destroy(&gate));
}
int main(void){
    uint8_t q[]={0,3,1,0x22,0,11,0,1,4,0,0,0,0,0,16,1,0,0};
    uint8_t r[]={2,3,1,0x22,0,7,0,2,4,0,0,0,0,0};
    assert(!lx_os_map_registers(bar,span));
    for(unsigned i=0;i<sizeof(q)+sizeof(r);++i){
        uint8_t *p=i<sizeof(q)?q+i:r+(i-sizeof(q));
        *p^=1;
        assert(!t733_regs_activate(bar,span,true,true,q,sizeof(q),r,sizeof(r)) && !mapped);
        *p^=1;
        reset_simulation();
    }
    for(unsigned i=0;i<9;++i){
        up=i!=0;dma=i!=1;ending=i==2;
        assert(!t733_regs_activate(bar+(i==3),span-(i==4),i!=5,i!=6,q,sizeof(q)-(i==7),r,sizeof(r)-(i==8)) && !mapped);
        reset_simulation();
    }
    assert(t733_regs_activate(bar,span,true,true,q,sizeof(q),r,sizeof(r)) && !mapped);
    assert(lx_os_map_registers(bar,span)==&mapped && mapped);
    assert(!lx_os_map_registers(bar+4096,span) && !lx_os_map_registers(bar,span+4096));
    ending=true;assert(!lx_os_map_registers(bar,span));ending=false;
    assert(!lx_os_regs_begin(NULL,0) && !lx_os_regs_begin(&up,0));
    assert(!lx_os_regs_begin(&mapped,1) && !lx_os_regs_begin(&mapped,0x180000));
    dma=false;assert(!lx_os_regs_begin(&mapped,0));dma=true;
    ending=true;
    assert(lx_os_regs_begin(&mapped,0));
    assert(lx_os_regs_begin(&mapped,0x17fffc));
    assert(!t733_regs_revoke() && !lx_os_regs_begin(&mapped,4));
    lx_os_regs_end();
    assert(!t733_regs_revoke());
    lx_os_regs_end();
    assert(t733_regs_revoke() && !lx_os_regs_begin(&mapped,0));
    ending=false;
    assert(!lx_os_map_registers(bar,span) && !t733_regs_activate(bar,span,true,true,q,sizeof(q),r,sizeof(r)));
    concurrent_close();
}

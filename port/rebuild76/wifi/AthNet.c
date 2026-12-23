#include "AthNet.h"
#include "AthAddress.h"
#include <sys/hakios.lx.h>
#include <sys/errno.h>
#include <string.h>
#ifdef KERNEL
#include <kern/locks.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
static LCK_GRP_DECLARE(group,"T733 network");
static LCK_MTX_DECLARE(queue_lock,&group);
static void lock(void){lck_mtx_lock(&queue_lock);}
static void unlock(void){lck_mtx_unlock(&queue_lock);}
static void wait_event(void){lck_mtx_sleep(&queue_lock,LCK_SLEEP_DEFAULT,(event_t)&queue_lock,THREAD_UNINT);}
static void wake(void){thread_wakeup((event_t)&queue_lock);}
#else
#include <pthread.h>
static pthread_mutex_t mu=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv=PTHREAD_COND_INITIALIZER;
static void lock(void){pthread_mutex_lock(&mu);}
static void unlock(void){pthread_mutex_unlock(&mu);}
static void wait_event(void){pthread_cond_wait(&cv,&mu);}
static void wake(void){pthread_cond_broadcast(&cv);}
#endif

struct frame {
    uint64_t generation;
    unsigned length;
    uint8_t bytes[T733_FRAME_MAX];
};
struct fifo {
    unsigned head,tail,peak;
    struct frame entries[T733_NET_SLOTS];
};
static struct fifo rx,tx;
static struct t733_net_stats state;
static bool running,closing,started,in_flight,carrier;
struct t733_net_stats t733_net_status(void){
    lock();
    struct t733_net_stats copy=state;
    copy.dropped=copy.closed+copy.invalid+copy.full+copy.stale;
    copy.tx_depth=tx.head-tx.tail;
    copy.rx_depth=rx.head-rx.tail;
    copy.tx_peak=tx.peak;
    copy.rx_peak=rx.peak;
    unlock();
    return copy;
}
bool t733_net_can_send(uint64_t *generation){
    lock();
    bool up=state.up;
    if(generation)*generation=state.generation;
    unlock();
    return up;
}
static int put(struct fifo *queue,uint64_t gen,const uint8_t *bytes,unsigned long n){
    if(!state.attached || !state.up || closing){++state.closed;return ENETDOWN;}
    if(state.generation!=gen){++state.stale;return ENETDOWN;}
    if(!bytes || n<14 || n>T733_FRAME_MAX){++state.invalid;return EMSGSIZE;}
    if(queue->head-queue->tail>=T733_NET_SLOTS){++state.full;return ENOBUFS;}
    struct frame *f=&queue->entries[queue->head++%T733_NET_SLOTS];
    unsigned depth=queue->head-queue->tail;
    if(depth>queue->peak)queue->peak=depth;
    f->generation=gen;
    f->length=(unsigned)n;
    memcpy(f->bytes,bytes,n);
    wake();
    return 0;
}
int t733_net_output(uint64_t gen,const uint8_t *bytes,unsigned long length){
    lock();
    int rc=put(&tx,gen,bytes,length);
    unlock();
    return rc;
}
void lx_os_net_input(const unsigned char *bytes,unsigned long length){
    lock();
    put(&rx,state.generation,bytes,length);
    unlock();
}
void lx_os_net_link(int up){
    lock();
    // The radio reports carrier before join() returns. Do not expose
    // traffic to BSD until the station worker confirms the selected AP.
    carrier=up && state.attached && !closing;
    if(!carrier && state.up){state.up=false;++state.generation;wake();}
    unlock();
}
int t733_net_confirm_link(void){
    lock();
    int error=(!carrier || !state.attached || closing)?ENETDOWN:state.up?EISCONN:0;
    if(!error){
        state.joined_tx=state.joined_rx=0;
        state.joined_tx_failed=state.joined_rx_failed=0;
        memset(state.address,0,sizeof(state.address));
        memset(state.refused,0,sizeof(state.refused));
        ++state.association;
        state.up=true;
        ++state.generation;
        wake();
    }
    unlock();
    return error;
}
// Called only with the link down under queue_lock, after the last frame
// callback has returned. The pump may still be posting a BSD link event.
static void discard_queued_locked(struct fifo *queue){
    state.stale+=queue->head-queue->tail;
    while(queue->head!=queue->tail){
        memset(&queue->entries[queue->tail%T733_NET_SLOTS],0,sizeof(struct frame));
        ++queue->tail;
    }
}
void t733_net_quiesce(void){
    lock();
    carrier=false;
    if(state.up){state.up=false;++state.generation;wake();}
    while(in_flight)wait_event();
    // Only the station worker confirms a new association. Reclaim these
    // slots before it can start another join, even if link delivery stalls.
    if(!state.up){
        discard_queued_locked(&tx);
        discard_queued_locked(&rx);
    }
    unlock();
}
static void handoff_failed(bool send,int rc){
    ++state.errors;
    if(send){
        ++state.tx_failed;
        state.tx_error=rc;
        if(rc==ENETDOWN)++state.tx_down;
        else if(rc==ENOBUFS || rc==ENOMEM)++state.tx_buf;
        else ++state.tx_other;
    }else{
        ++state.rx_failed;
        state.rx_error=rc;
        if(rc==ENETDOWN)++state.rx_down;
        else if(rc==ENOBUFS || rc==ENOMEM)++state.rx_buf;
        else if(rc==EINVAL || rc==EMSGSIZE)++state.rx_invalid;
        else ++state.rx_other;
    }
}
static void pump(void *arg){
    (void)arg;
    uint64_t seen=0;
    bool prefer_tx=false,announced=false;
    lock();
    for(;;){
        if(seen!=state.generation){
            // A disconnect and a new confirmation can both arrive
            // during a frame callback. Retire the previous carrier
            // first, then recheck the current generation after ifnet.
            if(announced && state.up){
                announced=false;
                unlock();
                t733_if_link(false);
                lock();
                continue;
            }
            seen=state.generation;
            if(announced==state.up)continue;
            announced=state.up;
            unlock();
            t733_if_link(announced);
            lock();
            continue;
        }
        if(closing)break;
        bool send=tx.head!=tx.tail,receive=rx.head!=rx.tail;
        if(!send && !receive){wait_event();continue;}
        struct fifo *q=(send && (!receive || prefer_tx))?&tx:&rx;
        prefer_tx=q==&rx;
        // Keep the slot reserved until the synchronous consumer returns.
        struct frame *f=&q->entries[q->tail%T733_NET_SLOTS];
        if(state.up && f->generation==seen){
            const unsigned association=state.association;
            in_flight=true;
            unlock();
            // Inspect our owned slot once before the synchronous handoff.
            // A rejected offer must not be counted as an offer delivered
            // to BSD. No packet data is retained beyond this handoff.
            enum t733_address_event event=t733_address_frame(f->bytes,f->length,q==&tx);
            int rc=q==&tx?lx_transmit(f->bytes,f->length):t733_if_input(f->bytes,f->length);
            lock();
            in_flight=false;
            if(!state.up || association!=state.association)wake();
            if(association==state.association){
                if(q==&tx){
                    if(rc)++state.joined_tx_failed;
                    else ++state.joined_tx;
                }else{
                    if(rc)++state.joined_rx_failed;
                    else ++state.joined_rx;
                }
                if(event!=T733_ADDRESS_EVENTS){
                    if(rc)++state.refused[event];
                    else ++state.address[event];
                }
            }
            if(rc)handoff_failed(q==&tx,rc);
            else if(q==&tx)++state.tx;
            else ++state.rx;
        }else ++state.stale;
        memset(f,0,sizeof(*f));
        ++q->tail;
    }
    discard_queued_locked(&tx);
    discard_queued_locked(&rx);
    running=false;
    wake();
    unlock();
}
// Scion offers the radio during lx_start(), before the initial scan.
// Record only a verified offer. ifnet_attach() posts KEV_DL_IF_ATTACHED,
// so BSD must wait for the corresponding IOService to be discoverable.
void lx_os_net_attach(const unsigned char *address){
    uint8_t own[6]={};
    if(!address || !lx_os_radio_address(own) || memcmp(address,own,6))return;
    lock();
    if(!started && !closing)state.offered=true;
    unlock();
}
int t733_net_attach(void){
    uint8_t own[6];
    if(!lx_os_radio_address(own))return ENXIO;
    lock();
    if(!state.offered || closing){unlock();return ENXIO;}
    if(started){unlock();return EBUSY;}
    started=true;
    unlock();
    int rc=t733_if_attach(own);
    if(!rc){
        rc=lx_os_thread("T733 WiFi network",pump,NULL);
        if(rc)t733_if_detach();
    }
    lock();
    state.error=rc;
    running=state.attached=!rc;
    unlock();
    return rc;
}
void t733_net_stop(void){
    lock();
    if(closing){unlock();return;}
    closing=true;
    carrier=false;
    if(state.up){state.up=false;++state.generation;}
    wake();
    while(running)wait_event();
    bool attached=state.attached;
    state.offered=state.attached=false;
    unlock();
    if(attached)t733_if_detach();
}

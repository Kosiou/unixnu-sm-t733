// Single WPSS endpoint for the T733. No network transport or hardware access.
#include "AthTransport.h"
#include <sys/hakios.qmi.h>
#include <sys/errno.h>
#include <string.h>
#ifdef KERNEL
#include <kern/locks.h>
#include <kern/thread.h>
static LCK_GRP_DECLARE(t733_group,"t733-wlfw");
static LCK_MTX_DECLARE(gate,&t733_group);
static LCK_MTX_DECLARE(dispatch,&t733_group);
#define lock(m) lck_mtx_lock(&(m))
#define unlock(m) lck_mtx_unlock(&(m))
#else
#include <pthread.h>
static pthread_mutex_t gate=PTHREAD_MUTEX_INITIALIZER,dispatch=PTHREAD_MUTEX_INITIALIZER;
#define lock(m) pthread_mutex_lock(&(m))
#define unlock(m) pthread_mutex_unlock(&(m))
#endif
enum { node_id=13,server_port=10,service_id=0x45,wlfw_instance=3,max_tx=6189 };
struct hakios_qrtr_port {
    hakios_qrtr_receive_t receive;
    hakios_qrtr_server_t server;
    void *context;
    bool requested,announced,closed;
    unsigned txn,message,length;
    uint8_t bytes[max_tx];
};
static struct hakios_qrtr_port link;
static unsigned get16(const uint8_t *p){return p[0]+256u*p[1];}
static struct hakios_qrtr_port *attach(hakios_qrtr_receive_t rx,hakios_qrtr_server_t server,void *context){
    if(!rx || !server || !context)return NULL;
    lock(gate);
    bool free=!link.closed && !link.context;
    if(free){link.receive=rx;link.server=server;link.context=context;}
    unlock(gate);
    return free?&link:NULL;
}
// Release is from the driver lifecycle thread after transactions have stopped.
// A new boot is required to reuse this endpoint, so stale replies cannot cross sessions.
// Prevent new callbacks or requests, then let the QMI worker finish or
// time out while its handle and condition variables are still valid.
void lx_os_wlfw_quiesce(void){
    lock(dispatch);lock(gate);
    link.closed=true;
    link.announced=false;
    link.requested=false;
    link.length=0;
    memset(link.bytes,0,sizeof(link.bytes));
    unlock(gate);unlock(dispatch);
}
static void detach(struct hakios_qrtr_port *p){
    if(p!=&link)return;
    lock(dispatch);lock(gate);
    memset(&link,0,sizeof(link));link.closed=true;
    unlock(gate);unlock(dispatch);
}
static int lookup(struct hakios_qrtr_port *p,uint32_t service,uint32_t version,uint32_t instance){
    if(p!=&link || service!=service_id || version!=1 || (instance && instance!=wlfw_instance))return EINVAL;
    lock(gate);
    int rc=link.context && !link.closed?0:ENXIO;
    if(!rc)link.requested=true;
    unlock(gate);
    return rc;
}
int t733_wlfw_announce(unsigned service,unsigned instance,unsigned node,unsigned port){
    if(service!=service_id || instance!=0x301 || node!=node_id || port!=server_port)return EINVAL;
    lock(dispatch);lock(gate);
    int rc=!link.requested?EAGAIN:link.announced?EALREADY:0;
    if(!rc)link.announced=true;
    unlock(gate);
    if(!rc)link.server(link.context,true,service,1,wlfw_instance,node,port);
    unlock(dispatch);
    return rc;
}
static int submit(struct hakios_qrtr_port *p,uint32_t node,uint32_t port,const void *data,size_t n){
    const uint8_t *q=data;
    if(p!=&link || node!=node_id || port!=server_port || !q || n<7 || n>max_tx ||
       q[0]!=QMI_REQUEST || !get16(q+3) || get16(q+5)!=n-7)return EINVAL;
    lock(gate);
    int rc=!link.announced?ENXIO:link.message?EBUSY:0;
    if(!rc){
        memcpy(link.bytes,q,n);link.length=(unsigned)n;
        link.txn=get16(q+1);link.message=get16(q+3);
    }
    unlock(gate);
    return rc;
}
int t733_wlfw_take(void *out,size_t capacity){
    lock(gate);
    int n=link.length;
    if(n>0){
        if(!out || capacity<link.length)n=-EMSGSIZE;
        else {
            memcpy(out,link.bytes,link.length);
            memset(link.bytes,0,link.length);link.length=0;
        }
    }
    unlock(gate);
    return n;
}
int t733_wlfw_deliver(unsigned node,unsigned port,const void *data,size_t n){
    const uint8_t *q=data;
    if(!q || n<7 || n>2048 || node!=node_id || port!=server_port ||
       get16(q+5)!=n-7 || (q[0]!=QMI_RESPONSE && q[0]!=QMI_INDICATION))return EINVAL;
    lock(dispatch);lock(gate);
    int rc=link.announced?0:ENXIO;
    if(!rc && q[0]==QMI_RESPONSE){
        if(!link.message || link.length || get16(q+1)!=link.txn || get16(q+3)!=link.message)rc=EPROTO;
        else link.message=0;
    }
    unlock(gate);
    if(!rc)link.receive(link.context,node,port,data,n);
    unlock(dispatch);
    return rc;
}
const struct hakios_qrtr_ops *t733_wlfw_ops(void){
    static const struct hakios_qrtr_ops ops={attach,submit,lookup,detach};
    return &ops;
}

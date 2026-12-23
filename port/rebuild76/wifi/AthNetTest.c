#include "AthNet.h"
#include <sys/hakios.lx.h>
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <string.h>
#include <unistd.h>

static atomic_bool inside,hold,online,receiving,hold_rx;
static atomic_uint sends,receives,ups,downs;
static atomic_int rx_error,tx_error;
static unsigned attached,detached;
static pthread_t worker;
static void (*entry)(void *);
static void *run(void *arg){entry(arg);return NULL;}
static const uint8_t mac[6]={2,3,4,5,6,7};
int lx_os_thread(const char *name,void (*fn)(void *),void *arg){
    assert(name && fn);
    entry=fn;
    return pthread_create(&worker,NULL,run,arg);
}
int lx_os_radio_address(unsigned char *dst){memcpy(dst,mac,6);return 1;}
int t733_if_attach(const uint8_t *address){assert(!memcmp(address,mac,6));++attached;return 0;}
void t733_if_detach(void){++detached;}
void t733_if_link(bool up){
    assert(online!=up);
    if(up)++ups;
    else ++downs;
    online=up;
}
int t733_if_input(const uint8_t *bytes,unsigned n){
    assert(online && n==14 && bytes[0]==8);
    receiving=true;
    while(hold_rx)usleep(100);
    int rc=atomic_exchange(&rx_error,0);
    if(rc){receiving=false;return rc;}
    ++receives;
    receiving=false;
    return 0;
}
int lx_transmit(const unsigned char *bytes,unsigned long n){
    assert(online && n==T733_FRAME_MAX && bytes[0]==9);
    inside=true;
    while(hold)usleep(100);
    int rc=atomic_exchange(&tx_error,0);
    if(rc){inside=false;return rc;}
    ++sends;
    inside=false;
    return 0;
}
static atomic_bool drained;
static void *disconnect(void *unused){
    t733_net_quiesce();
    assert(!inside && !receiving);
    drained=true;
    return unused;
}
int main(void){
    alarm(8);
    uint8_t packet[T733_FRAME_MAX]={9},shortpacket[14]={8};
    lx_os_net_attach(NULL);lx_os_net_attach(packet);
    assert(!attached && !t733_net_status().attached);
    lx_os_net_attach(mac);lx_os_net_attach(mac);
    int attach_error=t733_net_attach();
    assert(!attach_error);
    assert(attached==1 && t733_net_status().attached);
    assert(t733_net_output(0,packet,14)==ENETDOWN);
    assert(t733_net_confirm_link()==ENETDOWN);
    lx_os_net_link(1);
    assert(!online && !t733_net_status().up);
    assert(t733_net_output(0,packet,14)==ENETDOWN);
    lx_os_net_input(shortpacket,14);
    lx_os_net_link(0);
    assert(t733_net_confirm_link()==ENETDOWN && !receives);
    lx_os_net_link(1);
    assert(!t733_net_confirm_link() && t733_net_confirm_link()==EISCONN);
    uint64_t gen=t733_net_status().generation;
    assert(t733_net_output(gen,NULL,14)==EMSGSIZE);
    assert(t733_net_output(gen,packet,13)==EMSGSIZE);
    assert(t733_net_output(gen,packet,~0ul)==EMSGSIZE);
    hold=true;
    assert(!t733_net_output(gen,packet,sizeof(packet)));
    while(!inside)usleep(100);
    for(unsigned i=1;i<T733_NET_SLOTS;++i)assert(!t733_net_output(gen,packet,14));
    assert(t733_net_output(gen,packet,14)==ENOBUFS);
    lx_os_net_input(packet,14);
    lx_os_net_link(0);
    lx_os_net_link(1);
    assert(!t733_net_confirm_link());
    assert(t733_net_output(gen,packet,14)==ENETDOWN);
    lx_os_net_input(shortpacket,14);
    shortpacket[0]=0;
    hold=false;
    while(t733_net_status().dropped<T733_NET_SLOTS+6 || !receives)usleep(200);
    // The radio went down and came back while the pump was in transmit.
    // BSD must see a link-off before the second link-on, even when the
    // final carrier state is the same.
    assert(receives==1 && sends==1 && ups==2 && downs==1);
    // Preserve the errno from each synchronous handoff separately.
    // A failure at the ifnet input boundary does not imply a TX error.
    rx_error=ENETDOWN;
    shortpacket[0]=8;
    lx_os_net_input(shortpacket,14);
    while(!t733_net_status().rx_failed)usleep(100);
    struct t733_net_stats counters=t733_net_status();
    assert(counters.rx_error==ENETDOWN && !counters.tx_error && !counters.tx_failed);
    tx_error=ENOBUFS;
    assert(!t733_net_output(t733_net_status().generation,packet,sizeof(packet)));
    while(!t733_net_status().tx_failed)usleep(100);
    counters=t733_net_status();
    assert(counters.errors==2 && counters.tx_failed==1 && counters.rx_failed==1);
    assert(counters.tx_error==ENOBUFS && counters.rx_error==ENETDOWN);
    assert(counters.tx==1 && counters.rx==1);
    assert(!t733_net_output(t733_net_status().generation,packet,sizeof(packet)));
    while(t733_net_status().tx<2)usleep(200);
    // Disconnect while the pump is handing a frame to ifnet. The
    // queued second frame must not cross the generation change.
    pthread_t caller;
    hold_rx=true;
    shortpacket[0]=8;
    lx_os_net_input(shortpacket,14);
    while(!receiving)usleep(100);
    lx_os_net_input(shortpacket,14);
    assert(!pthread_create(&caller,NULL,disconnect,NULL));
    while(t733_net_status().up)usleep(100);
    assert(!drained && t733_net_confirm_link()==ENETDOWN);
    hold_rx=false;
    assert(!pthread_join(caller,NULL) && drained && !receiving);
    while(online)usleep(100);
    assert(receives==2 && ups==2 && downs==2);
    lx_os_net_link(1);
    assert(!t733_net_confirm_link());
    drained=false;
    hold=true;gen=t733_net_status().generation;
    assert(!t733_net_output(gen,packet,sizeof(packet)));
    while(!inside)usleep(100);
    assert(!pthread_create(&caller,NULL,disconnect,NULL));
    while(t733_net_status().up)usleep(100);
    assert(t733_net_confirm_link()==ENETDOWN);
    assert(!drained && t733_net_output(gen,packet,sizeof(packet))==ENETDOWN);
    hold=false;
    assert(!pthread_join(caller,NULL) && drained && !inside);
    t733_net_stop();
    assert(!pthread_join(worker,NULL));
    t733_net_stop();
    lx_os_net_link(1);
    assert(t733_net_confirm_link()==ENETDOWN);
    assert(!online && ups==3 && downs==3 && detached==1 && !t733_net_status().attached);
    assert(t733_net_status().tx==3 && t733_net_status().rx==2 && t733_net_status().errors==2);
}

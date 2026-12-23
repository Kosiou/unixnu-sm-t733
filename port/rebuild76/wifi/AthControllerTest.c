// Exercise lifecycle, real QMI dispatch and station worker in parallel.
// Only the radio end and BSD network attachment are simulated.
#include "AthController.h"
#include "AthApple.h"
#include "AthRegistry.h"
#include "AthReturn.h"
#include "AthTransport.h"
#include "AthStation.h"
#include "AthProfile.h"
#include "AthNet.h"
#include <sys/hakios.lx.h>
#include <sys/hakios.qmi.h>
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

struct work {pthread_t thread;void (*fn)(void *);void *arg;};
static struct work jobs[3];
static pthread_mutex_t gate=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv=PTHREAD_COND_INITIALIZER;
static atomic_uint created,attached,stopped;
static atomic_bool connected,done,started;
static bool registry_fail,registry_live,scan_fail,irq_fail,thread_fail,no_interface,abort_early;
static void *entry(void *p){struct work *w=p;w->fn(w->arg);return NULL;}
void lx_os_lock(void){assert(!pthread_mutex_lock(&gate));}
void lx_os_unlock(void){assert(!pthread_mutex_unlock(&gate));}
int lx_os_sleep(const void *event,unsigned long long ns){
    assert(event);
    if(!ns)return pthread_cond_wait(&cv,&gate);
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME,&ts);
    ts.tv_nsec+=ns;
    if(ts.tv_nsec>=1000000000){++ts.tv_sec;ts.tv_nsec-=1000000000;}
    return pthread_cond_timedwait(&cv,&gate,&ts);
}
void lx_os_wakeup(const void *event){assert(event && !pthread_cond_broadcast(&cv));}
unsigned long long lx_os_nanoseconds(void){
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return ts.tv_sec*1000000000ull+ts.tv_nsec;
}
int lx_os_thread(const char *name,void (*fn)(void *),void *arg){
    if(thread_fail)return EAGAIN;
    unsigned i=created++;
    assert(i<3 && name && fn);
    jobs[i].fn=fn;jobs[i].arg=arg;
    return pthread_create(&jobs[i].thread,NULL,entry,&jobs[i]);
}
static bool ok(void){return true;}
static bool no(void){return false;}
bool t733_dma_ready(void){return true;}
bool t733_irq_ready(void){return false;}
int t733_irq_stop(void){return irq_fail?EIO:0;}
bool t733_regs_revoke(void){assert(stopped);return true;}
static bool cancel_attach,cancel_publish,cancel_copy,published;
static atomic_uint status_replies;
const char *platform_identity(void){return "com.apple.wifi.manager";}
bool entitled(const char *key){return !strcmp(key,"com.apple.wifi.manager-access");}
int copyout(const void *src,uint64_t addr,size_t size){
    if(addr==0x20000){
        const uint32_t expected[2]={1,0};
        assert(size==sizeof(expected) && !memcmp(src,expected,sizeof(expected)));
        ++status_replies;
        return 0;
    }
    assert(addr==0x10000 && size==24);
    uint32_t data[6]={1,1,1};
    assert(!memcmp(src,data,size));
    return 0;
}
int copyin(uint64_t addr,void *dst,size_t size){
    assert(cancel_copy && addr==0x10000 && size==4);
    uint32_t version=1;
    memcpy(dst,&version,4);
    t733_driver_stop(0);
    return 0;
}
void post(unsigned event,void *data,unsigned n){(void)event;(void)data;(void)n;assert(false);}
static int query(void){
    unsigned before=status_replies;
    struct t733_apple_req req={.name="en0",.type=13,.value=-1,.size=8,.address=0x20000};
    int err=t733_apple_ioctl(T733_WIFI_GET,&req);
    assert(status_replies==before+!err);
    if(!err)assert(req.value==0);
    return err;
}
static int request_scan(void){
    struct t733_apple_req req={.name="en0",.type=10,.size=5520,.address=0x10000};
    return t733_apple_ioctl(T733_WIFI_SET,&req);
}
void t733_registry_publish(void){
    assert(!published && registry_live && attached && t733_driver_status().phase==T733_PUBLISHING);
    assert(!query());
    struct t733_apple_req power={.name="en0",.type=19,.size=24,.address=0x10000};
    assert(!t733_apple_ioctl(T733_WIFI_GET,&power));
    assert(request_scan()==ENXIO);
    published=true;
    if(cancel_publish){
        t733_driver_stop(0);
        assert(query()==ENXIO);
    }
}
int t733_registry_start(const unsigned char *mac){
    assert(query()==ENXIO);
    if(cancel_attach)t733_driver_stop(0);
    assert(!attached && t733_net_status().offered && mac[0]==2 && !registry_live);
    if(registry_fail)return ENOMEM;
    registry_live=true;return 0;
}
int t733_registry_stop(void){
    assert(query()==ENXIO);
    if(registry_live)assert(attached || cancel_attach || no_interface);
    registry_live=false;return 0;
}
int t733_if_attach(const uint8_t *address){
    assert(address && address[0]==2);
    if(no_interface)return ENXIO;
    ++attached;return 0;
}
void t733_if_link(bool up){assert(!up);}
int t733_if_input(const uint8_t *bytes,unsigned n){(void)bytes;(void)n;assert(false);return EIO;}
int lx_transmit(const unsigned char *bytes,unsigned long n){(void)bytes;(void)n;assert(false);return EIO;}
void t733_if_detach(void){assert(attached==1 && !registry_live);--attached;}
static struct qmi_handle h;
static int arrive(struct qmi_handle *handle,struct qmi_service *s){
    assert(!pthread_equal(pthread_self(),jobs[0].thread));
    assert(!hakios_qmi_connect(handle->sock,s->node,s->port));
    connected=true;return 0;
}
static void ask(unsigned id){
    static const struct qmi_elem_info empty[]={{.data_type=QMI_EOTI}};
    static const struct qmi_elem_info reply[]={
        {QMI_STRUCT,1,sizeof(struct qmi_response_type_v01),NO_ARRAY,2,0,qmi_response_type_v01_ei},
        {.data_type=QMI_EOTI}};
    struct qmi_txn txn;
    struct qmi_response_type_v01 out={1,1};
    assert(qmi_txn_init(&h,&txn,reply,&out)>=0);
    assert(!qmi_send_request(&h,NULL,&txn,id,0,empty,&out));
    assert(hakios_qmi_txn_wait_ms(&txn,1000)==14 && !out.result && !out.error);
}
static int scan(const struct hakios_sta_scan *s){
    assert(s->passive && s->frequency_count==1 && !pthread_equal(pthread_self(),jobs[0].thread));
    return scan_fail?ETIMEDOUT:0;
}
static void heard(void (*each)(const struct hakios_sta_bss *,void *),void *arg){
    struct hakios_sta_bss b={.bssid={2},.frequency=2412,.rssi=-55,.elements_length=2};
    each(&b,arg);
}
static unsigned channels(struct hakios_sta_channel *c,unsigned n){
    assert(n>0);c[0]=(struct hakios_sta_channel){2412,1};return 1;
}
int lx_start(void){
    static const struct qmi_ops ops={.new_server=arrive};
    assert(!qmi_handle_init(&h,8192,&ops,NULL));
    assert(!qmi_add_lookup(&h,0x45,1,3));
    started=true;
    while(!connected)usleep(100);
    ask(0x24);
    if(abort_early){assert(lx_os_option("wifi_ending"));return ECANCELED;}
    unsigned char address[6];
    assert(lx_os_radio_address(address));
    lx_os_net_attach(address);
    lx_os_station(&(struct hakios_sta_ops){.scan=scan,.heard=heard,.channels=channels});
    return 0;
}
void lx_stop(void){
    assert(!attached && lx_os_option("wifi_ending"));
    lx_os_station(NULL);
    ask(0x4c);
    qmi_handle_release(&h);
    ++stopped;
    done=true;
}
int main(int argc,char **argv){
    alarm(5);
    assert(argc==2);
    cancel_attach=!strcmp(argv[1],"cancel-attach");
    cancel_publish=!strcmp(argv[1],"cancel-publish");
    cancel_copy=!strcmp(argv[1],"cancel-copy");
    registry_fail=!strcmp(argv[1],"registry");
    scan_fail=!strcmp(argv[1],"timeout");
    irq_fail=!strcmp(argv[1],"irq");
    no_interface=!strcmp(argv[1],"interface");
    abort_early=!strcmp(argv[1],"abort");
    thread_fail=!strcmp(argv[1],"thread");
    assert(t733_driver_start()==ENXIO && !created);
    static unsigned char db[24278],board[59900];
    struct t733_ath_profile p={db,board,sizeof(db),sizeof(board),0,ok,no,ok,no,{2,4,6,8,10,12}};
    assert(!t733_ath_publish(&p));
    assert(t733_driver_start()==ENXIO && !created);
    assert(t733_radio_claim());
    if(thread_fail){
        assert(t733_driver_start()==EAGAIN && t733_driver_status().phase==T733_RETURNED && !created);
        assert(t733_driver_status().launchFailed);
        return 0;
    }
    assert(!t733_driver_start() && t733_driver_start()==EBUSY);
    while(!started)usleep(100);
    if(abort_early)t733_driver_stop(EPROTO);
    assert(!t733_wlfw_announce(0x45,0x301,13,10));
    unsigned count=0;
    while(!done){
        uint8_t buf[7];
        int n=t733_wlfw_take(buf,sizeof(buf));
        if(n){
            assert(n==7 && buf[3]==(count?0x4c:0x24));
            ++count;
            uint8_t rx[]={2,buf[1],buf[2],buf[3],0,7,0,2,4,0,0,0,0,0};
            assert(!t733_wlfw_deliver(13,10,rx,sizeof(rx)));
        }
        struct t733_driver_status s=t733_driver_status();
        if(s.phase==T733_SERVING && !s.requested){
            assert(published && !cancel_attach && !cancel_publish && !query());
            if(cancel_copy)assert(request_scan()==ENXIO);
            assert(s.channels==1 && s.stations==1 && !s.error && attached);
            t733_driver_stop(0);
        }
        usleep(200);
    }
    for(unsigned i=0;i<created;++i)assert(!pthread_join(jobs[i].thread,NULL));
    struct t733_driver_status s=t733_driver_status();
    assert(status_replies==(published?(cancel_publish?1u:2u):0u));
    assert(published==!(registry_fail || cancel_attach || abort_early || no_interface || scan_fail));
    assert(s.irqStopped==!irq_fail && !s.launchFailed);
    assert(count==2 && stopped==1 && s.phase==T733_RETURNED && s.requested);
    assert(s.error==(registry_fail?ENOMEM:abort_early?EPROTO:irq_fail?EIO:no_interface?ENXIO:scan_fail?ETIMEDOUT:0));
    assert(!t733_scan_status().attached && !t733_net_status().attached);
}

#include "AthStation.h"
#include "AthController.h"
#include "AthNet.h"
#include <sys/hakios.lx.h>
#include <sys/errno.h>
#include <string.h>

// One lifecycle owner attaches/withdraws from outside the worker. lx_os_lock
// protects the state below. Never hold it while calling a station operation.
struct scan_data {
    struct hakios_sta_scan request;
    struct hakios_sta_bss entries[T733_BSS_MAX];
    uint64_t collected_ns[T733_BSS_MAX];
    unsigned count,rejected,overflow;
    struct hakios_sta_channel channels[64];
};
static struct scan_data data;
// Publish the complete plan before entering radio.scan(). The worker
// owns data while busy, so readers must never borrow data.channels.
// The snapshot is valid only for the current powered generation.
static struct {
    uint64_t generation;
    struct hakios_sta_channel entries[64];
    unsigned count,reads_during_scan;
} published_plan;
static struct t733_scan_info status;
static struct hakios_sta_ops radio;
static bool running,closing,queued,power_target;
static unsigned state_readers;
static struct t733_join_info link_state;
static struct hakios_sta_join selected;
static void scrub(void *p,unsigned size){
    volatile unsigned char *b=p;
    while(size--)*b++=0;
}
static bool same_name(const struct hakios_sta_bss *b,const struct hakios_sta_join *j){
    return b->ssid_length && b->ssid_length<=sizeof(b->ssid) && b->ssid_length==j->ssid_length &&
           !memcmp(b->ssid,j->ssid,b->ssid_length);
}
static bool same_ap(const struct hakios_sta_bss *b,const struct hakios_sta_join *j){
    return same_name(b,j) && !memcmp(b->bssid,j->bssid,6);
}
static bool nonempty(const uint8_t *bytes,unsigned n){
    unsigned any=0;
    for(unsigned i=0;i<n;++i)any|=bytes[i];
    return any!=0;
}
static bool joinable(unsigned frequency){
    for(unsigned i=0;i<status.channels;++i)
        if(data.channels[i].frequency==frequency)return data.channels[i].flags==0;
    return false;
}
// During scanning, report even unsupported networks. During selection the
// SSID, primary channel and security must match the same complete beacon.
enum { SCAN_ONLY=-1, PRIVACY=0x10 };
// Match the radio's supported WPA2 profile before ranking same-name BSSs.
// A stronger enterprise, SAE-only or PMF-required BSS is not a PSK target.
static bool supports_psk(const uint8_t *p,unsigned n){
    if(n<18 || memcmp(p,"\x01\x00\x00\x0f\xac\x04",6))return false;
    p+=6;n-=6;
    for(unsigned list=0;list<2;list++){
        if(n<2)return false;
        unsigned count=p[0]|((unsigned)p[1]<<8);
        p+=2;n-=2;
        if(!count || count>n/4)return false;
        bool supported=false;
        for(unsigned i=0;i<count;i++,p+=4,n-=4)
            if(!memcmp(p,"\x00\x0f\xac",3) && p[3]==(list?2:4))supported=true;
        if(!supported)return false;
    }
    return !n || (n>=2 && !(p[0]&0x40));
}
static bool beacon(unsigned frequency,const uint8_t *ssid,unsigned ssid_length,int security,
                   unsigned capability,const uint8_t *elements,unsigned size){
    if(!elements || size>HAKIOS_STA_ELEMENTS_MOST || ssid_length>32)return false;
    const bool open=security==HAKIOS_STA_OPEN;
    // Only infrastructure BSSs without privacy may be joined as open.
    if(open && (capability & (PRIVACY|3))!=1)return false;
    if(security==HAKIOS_STA_WPA2_PSK && (capability&(PRIVACY|3))!=(PRIVACY|1))return false;
    bool named=false,ds=false,rsn=false;
    for(unsigned pos=0;pos<size;){
        if(size-pos<2)return false;
        unsigned id=elements[pos++],n=elements[pos++];
        if(n>size-pos)return false;
        const uint8_t *value=elements+pos;
        if(id==0){
            if(named || n>32 || (!n && security!=SCAN_ONLY) ||
               (n && (n!=ssid_length || memcmp(value,ssid,n))))return false;
            named=true;
        }else if(id==3){
            unsigned primary=frequency<4000?(frequency-2407)/5:(frequency-5000)/5;
            if(ds || n!=1 || value[0]!=primary)return false;
            ds=true;
        }else if(id==48 && security!=SCAN_ONLY){
            if(open || rsn || !supports_psk(value,n))return false;
            rsn=true;
        }else if(open){
            // Reject WAPI, RSNXE, WPA, OSEN and OWE transition elements even
            // if the beacon omitted its privacy bit. WMM is not WPA.
            if(id==68 || id==244 || (id==255 && !n))return false;
            if(id==221){
                if(n<3)return false;
                if(!memcmp(value,"\x00\x50\xf2",3) && (n<4 || value[3]==1))return false;
                if(!memcmp(value,"\x50\x6f\x9a",3) && (n<4 || value[3]==0x12 || value[3]==0x1c))return false;
            }
        }
        pos+=n;
    }
    return named && (security==SCAN_ONLY || open || (security==HAKIOS_STA_WPA2_PSK && rsn));
}
static bool matches(const struct hakios_sta_bss *b,int security){
    return beacon(b->frequency,b->ssid,b->ssid_length,security,b->capability,b->elements,b->elements_length);
}
// The radio may refresh its cache between scanning and joining. Revalidate
// the actual beacon before any authentication and again before carrier up.
int lx_os_join_channel_allowed(const struct hakios_sta_join *request,const uint8_t *address,unsigned frequency,
                               unsigned capability,const uint8_t *elements,unsigned length){
    lx_os_lock();
    bool ok=request==&selected && address && status.attached && !closing && !t733_driver_ending() &&
        status.powered && !status.power_busy && !status.link_error && link_state.joining &&
        !link_state.cancel_requested && link_state.security==request->security &&
        link_state.index<status.count && data.entries[link_state.index].frequency==frequency &&
        !memcmp(data.entries[link_state.index].bssid,address,6) && joinable(frequency) &&
        beacon(frequency,request->ssid,request->ssid_length,request->security,capability,elements,length);
    lx_os_unlock();
    return ok;
}
static int check_security(const struct hakios_sta_bss *b,const struct hakios_sta_join *j){
    if(j->security==SCAN_ONLY || !matches(b,j->security))return ENOTSUP;
    if(j->security==HAKIOS_STA_OPEN)
        return j->passphrase_length || nonempty(j->passphrase,sizeof(j->passphrase)) ||
            nonempty(j->pmk,sizeof(j->pmk))?EINVAL:0;
    // The radio checks the selected AP's cipher and AKM before associating.
    bool key=nonempty(j->pmk,sizeof(j->pmk));
    if(!j->passphrase_length)return key?0:EINVAL;
    if(key || j->passphrase_length<8 || j->passphrase_length>63)return EINVAL;
    return 0;
}

static t733_station_listener listener;
void t733_station_listen(t733_station_listener fn){
    lx_os_lock();listener=fn;lx_os_unlock();
}
// Post only after the scan or connection state is visible. No callback
// under the radio lock. Callbacks live for the lifetime of the kernel.
static void notify(unsigned event,int rc){
    t733_station_listener fn=listener;
    if(!closing && fn){
        lx_os_unlock();fn(event,rc);lx_os_lock();
    }
}
static bool allowed(const struct hakios_sta_scan *s,unsigned f){
    for(unsigned i=0;i<s->frequency_count;++i)if(s->frequencies[i]==f)return true;
    return false;
}
static int plan(struct hakios_sta_scan *request){
    struct hakios_sta_channel channels[128];
    unsigned n=radio.channels(channels,128);
    if(n>128)return EOVERFLOW;
    request->passive=true;
    for(unsigned i=0;i<n;++i){
        unsigned f=channels[i].frequency;
        if(channels[i].flags & ~HAKIOS_STA_CHANNEL_PASSIVE)continue;
        if(!((f>=2412 && f<=2472 && (f-2412)%5==0) ||
             (f>=5180 && f<=5240 && (f-5180)%20==0) ||
             (f>=5745 && f<=5825 && (f-5745)%20==0)))continue;
        if(!allowed(request,f)){
            if(request->frequency_count>=64)return EOVERFLOW;
            data.channels[request->frequency_count]=channels[i];
            request->frequencies[request->frequency_count++]=(uint16_t)f;
        }else{
            for(unsigned k=0;k<request->frequency_count;++k)
                if(request->frequencies[k]==f)data.channels[k].flags|=channels[i].flags;
        }
    }
    // An empty list would make lx_80211 ask for every channel.
    return request->frequency_count?0:ENXIO;
}
static bool valid(const struct hakios_sta_bss *b){
    if(!b || b->ssid_length>sizeof(b->ssid) || b->elements_length>sizeof(b->elements) ||
       (b->bssid[0]&1) || b->rssi>0 || b->rssi< -127 || !allowed(&data.request,b->frequency))return false;
    unsigned any=0;
    for(unsigned i=0;i<6;++i)any|=b->bssid[i];
    if(!any)return false;
    return matches(b,SCAN_ONLY);
}
static void publish_plan_locked(void){
    unsigned n=data.request.frequency_count;
    published_plan.count=0;
    if(!n || n>64)return;
    memcpy(published_plan.entries,data.channels,n*sizeof(data.channels[0]));
    published_plan.generation=status.generation;
    published_plan.count=n;
}
// Zero denotes an unavailable RSSI, never a stronger reading than -1 dBm.
// Equal readings prefer the fresher report, then retain the first entry.
static bool better(const struct hakios_sta_bss *b,const struct hakios_sta_bss *prior){
    if(b->rssi!=prior->rssi)return b->rssi && (!prior->rssi || b->rssi>prior->rssi);
    return b->age_ms<prior->age_ms;
}
static void collect(const struct hakios_sta_bss *b,void *arg){
    (void)arg;
    if(!valid(b)){++data.rejected;return;}
    unsigned i=0;
    for(;i<data.count;++i)if(!memcmp(data.entries[i].bssid,b->bssid,6))break;
    if(i==T733_BSS_MAX){++data.overflow;return;}
    if(i<data.count && !better(b,&data.entries[i]))return;
    if(i==data.count)++data.count;
    struct hakios_sta_bss *out=&data.entries[i];
    memset(out,0,sizeof(*out));
    memcpy(out->bssid,b->bssid,6);
    memcpy(out->ssid,b->ssid,b->ssid_length);
    out->ssid_length=b->ssid_length;
    out->frequency=b->frequency;
    out->rssi=b->rssi;
    out->beacon_interval=b->beacon_interval;
    out->capability=b->capability;
    out->age_ms=b->age_ms;
    data.collected_ns[i]=lx_os_nanoseconds();
    out->elements_length=b->elements_length;
    memcpy(out->elements,b->elements,b->elements_length);
}
// Invoked with the lifecycle lock held. The selected request belongs
// exclusively to this worker from enqueue until the sensitive copy is wiped.
static bool cancelled_locked(bool joining){
    return closing || t733_driver_ending() ||
        (joining && (link_state.cancel_requested || status.link_error || status.power_busy));
}
static void association(void){
    bool joining=link_state.joining;
    // An unsolicited loss leaves the driver's station and channel allocated.
    // Keep the cause until teardown completes, including across radio.leave().
    int loss=joining?0:status.link_error;
    bool cancelled=cancelled_locked(joining);
    lx_os_unlock();
    int rc=ECANCELED;
    if(!cancelled){
        t733_net_quiesce();
        rc=joining?radio.join(&selected):radio.leave();
        if(!rc && joining){
            struct hakios_sta_state state={};
            radio.state(&state);
            if(state.phase!=HAKIOS_STA_JOINED || !same_ap(&state.bss,&selected) || !valid(&state.bss) ||
               !lx_os_join_channel_allowed(&selected,state.bss.bssid,state.bss.frequency,
                                           state.bss.capability,state.bss.elements,state.bss.elements_length))rc=EPROTO;
        }
    }
    scrub(&selected,sizeof(selected));
    lx_os_lock();
    if(cancelled_locked(joining))rc=ECANCELED;
    if(!rc && joining)rc=t733_net_confirm_link();
    if(rc && joining && !cancelled){
        lx_os_unlock();
        t733_net_quiesce();
        int leave=radio.leave();
        lx_os_lock();
        if(leave)status.link_error=leave;
        if(link_state.cancel_requested)rc=ECANCELED;
    }
    if(!rc || joining)link_state.joined=joining && !rc;
    link_state.error=rc?rc:loss;
    link_state.joining=link_state.leaving=link_state.cancel_requested=false;
    status.busy=false;
    if(loss){
        if(rc && !closing && !t733_driver_ending()){
            lx_os_unlock();
            t733_driver_stop(rc);
            lx_os_lock();
        }
        notify(HAKIOS_STA_LINK,loss);
        return;
    }
    if(joining)notify(HAKIOS_STA_JOIN_DONE,rc);
    if(!rc && (!joining || (link_state.joined && !link_state.leaving && !status.power_busy)))
        notify(HAKIOS_STA_LINK,joining?1:0);
}
// Power means the station interface, never PAS or the shared supply.
// Only this worker calls into the radio. A request arriving during a scan
// or association runs after that operation relinquishes the interface.
static void change_power(void){
    const bool on=power_target;
    const bool was_joined=link_state.joined;
    lx_os_unlock();
    int rc=ECANCELED,shutdown_error=0;
    if(!t733_driver_ending()){
        if(!on)t733_net_quiesce();
        rc=radio.power(on);
        // Refresh allowed channels before POWER_CHANGED. A consumer can
        // ask for them before requesting its first scan after re-enable.
        if(!rc){
            memset(&data,0,sizeof(data)); // power_busy excludes readers
            if(on)rc=plan(&data.request);
        }
        // A failed start can leave allocated vif memory or a started radio.
        // A failed shutdown leaves interface ownership uncertain.
        if(rc)shutdown_error=on?radio.power(false):rc;
        if(shutdown_error)t733_driver_stop(shutdown_error);
    }
    lx_os_lock();
    if(!rc){
        status=(struct t733_scan_info){.generation=status.generation+1,
            .attached=!closing,.powered=on,.channels=data.request.frequency_count};
        publish_plan_locked();
        link_state=(struct t733_join_info){.sequence=link_state.sequence+1};
        scrub(&selected,sizeof(selected));
    }else{
        status.power_error=rc;
        status.power_busy=false;
        if(!on && was_joined){
            link_state.joined=false;
            link_state.error=status.link_error=rc;
        }
    }
    if(!on && was_joined)notify(HAKIOS_STA_LINK,rc);
    notify(HAKIOS_STA_POWER,status.powered);
}
static void worker(void *arg){
    (void)arg;
    lx_os_lock();
    while(!closing){
        while(!queued && !status.power_busy && !closing)lx_os_sleep(&queued,0);
        while(state_readers)lx_os_sleep(&state_readers,0);
        if(closing)break;
        if(!queued && status.power_busy){
            change_power();
            continue;
        }
        queued=false;
        if(link_state.joining || link_state.leaving){
            association();
            continue;
        }
        lx_os_unlock();
        // Only the worker may touch data while busy. Publish all or nothing.
        memset(&data,0,sizeof(data));
        int error=plan(&data.request);
        lx_os_lock();
        bool cancelled=closing || status.link_error || status.power_busy || t733_driver_ending();
        if(!error && !cancelled)publish_plan_locked();
        lx_os_unlock();
        if(!error && !cancelled)error=radio.scan(&data.request);
        if(!error && !cancelled)radio.heard(collect,NULL);
        lx_os_lock();
        if(cancelled || closing || status.link_error || status.power_busy || t733_driver_ending())error=ECANCELED;
        status.channels=data.request.frequency_count;
        status.count=error?0:data.count;
        status.rejected=data.rejected;
        status.overflow=data.overflow;
        status.error=error;
        status.busy=false;
        notify(HAKIOS_STA_SCAN_DONE,error);
    }
    running=false;
    lx_os_wakeup(&running);
    lx_os_unlock();
}
void lx_os_station(const struct hakios_sta_ops *ops){
    lx_os_lock();
    if(!ops){
        closing=true;
        status.attached=false;
        published_plan.count=0;
        lx_os_wakeup(&queued);
        while(state_readers)lx_os_sleep(&state_readers,0);
        while(running)lx_os_sleep(&running,0);
        queued=false;
        scrub(&selected,sizeof(selected));
        link_state=(struct t733_join_info){.sequence=link_state.sequence+1,.error=ENXIO};
        memset(&radio,0,sizeof(radio));
        status=(struct t733_scan_info){.generation=status.generation+1,.error=ENXIO};
        lx_os_unlock();
        memset(&data,0,sizeof(data));
        lx_os_lock();
        closing=false;
        lx_os_unlock();
        return;
    }
    if(running || closing){lx_os_unlock();return;}
    if(!ops->scan || !ops->heard || !ops->channels){status.error=EINVAL;lx_os_unlock();return;}
    radio=*ops;
    link_state=(struct t733_join_info){.sequence=link_state.sequence+1};
    running=true;
    lx_os_unlock();
    int error=lx_os_thread("T733 WiFi station",worker,NULL);
    lx_os_lock();
    if(error){
        running=false;
        lx_os_wakeup(&running);
    }
    status.error=error;
    status.powered=status.attached=!error && !closing;
    lx_os_unlock();
}
void lx_os_station_lost(int error){
    lx_os_lock();
    // Explicit leave and power-off already own teardown and notification.
    // Never remove a vif from its own completion or receive callback.
    if(status.attached && !link_state.leaving && !status.power_busy && !t733_driver_ending()){
        bool retire=link_state.joined;
        status.link_error=error?error:ECONNRESET;
        link_state.joined=false;
        link_state.error=status.link_error;
        status.count=0;
        ++status.generation;
        if(retire){
            ++link_state.sequence;
            link_state.leaving=true;
            status.busy=queued=true;
            lx_os_wakeup(&queued);
        }else{
            notify(HAKIOS_STA_LINK,status.link_error);
        }
    }
    lx_os_unlock();
}
int t733_station_power(bool on){
    lx_os_lock();
    int rc=(!status.attached || t733_driver_ending())?ENXIO:
        status.power_busy?(on==power_target?0:EBUSY):
        (status.powered==on || radio.power)?0:ENOTSUP;
    if(!rc && !status.power_busy && status.powered!=on){
        power_target=on;
        status.power_busy=true;
        status.power_error=0;
        lx_os_wakeup(&queued);
    }
    lx_os_unlock();
    return rc;
}
static int ready(void){
    if(!status.attached || t733_driver_ending())return ENXIO;
    if(status.power_busy || status.busy)return EBUSY;
    if(!status.powered || status.power_error)return ENETDOWN;
    return 0;
}
int t733_scan_passive(void){
    lx_os_lock();
    int error=ready()?:link_state.joined?EISCONN:0;
    if(!error){
        status=(struct t733_scan_info){.generation=status.generation+1,.busy=true,.attached=true,.powered=true};
        published_plan.count=0;
        queued=true;
        lx_os_wakeup(&queued);
    }
    lx_os_unlock();
    return error;
}
void t733_station_snapshot_locked(struct t733_scan_info *scan,struct t733_join_info *link){
    if(scan){
        *scan=status;
        scan->busy|=scan->power_busy;
        scan->plan_reads_during_scan=published_plan.reads_during_scan;
    }
    if(link)*link=link_state;
}
void t733_station_snapshot(struct t733_scan_info *scan,struct t733_join_info *link){
    lx_os_lock();
    t733_station_snapshot_locked(scan,link);
    lx_os_unlock();
}
struct t733_scan_info t733_scan_status(void){
    struct t733_scan_info copy;
    t733_station_snapshot(&copy,NULL);
    return copy;
}
int t733_scan_result(uint64_t gen,unsigned index,struct hakios_sta_bss *out){
    if(!out)return EINVAL;
    memset(out,0,sizeof(*out));
    lx_os_lock();
    int error=!status.attached?ENXIO:gen!=status.generation?ESTALE:ready()?:
              status.error?status.error:index>=status.count?ENOENT:0;
    if(!error){
        *out=data.entries[index];
        // The radio supplied the age at collection. Advance only the copy
        // returned to this reader, even if the UI enumerates a scan twice.
        uint64_t now=lx_os_nanoseconds(), at=data.collected_ns[index];
        uint64_t elapsed=now>=at?(now-at)/1000000ULL:0;
        out->age_ms=elapsed>UINT32_MAX-out->age_ms?UINT32_MAX:out->age_ms+(uint32_t)elapsed;
    }
    lx_os_unlock();
    return error;
}
static int join_ready(uint64_t gen){
    return ready()?:link_state.joined?EISCONN:
           !radio.join || !radio.state || !radio.leave?ENOTSUP:
           gen!=status.generation || status.link_error || status.error?ESTALE:0;
}
// Both entry points hold the station lock from validation to publication.
// Copy credentials once, binding the worker to the actual selected BSSID.
static void enqueue_locked(unsigned index,const struct hakios_sta_join *j){
    memcpy(selected.ssid,j->ssid,j->ssid_length);
    selected.ssid_length=j->ssid_length;
    memcpy(selected.bssid,data.entries[index].bssid,6);
    selected.security=j->security;
    selected.passphrase_length=j->passphrase_length;
    if(j->passphrase_length)memcpy(selected.passphrase,j->passphrase,j->passphrase_length);
    else if(j->security==HAKIOS_STA_WPA2_PSK)memcpy(selected.pmk,j->pmk,sizeof(selected.pmk));
    link_state=(struct t733_join_info){.joining=true,.sequence=link_state.sequence+1,.index=index,.security=j->security};
    status.busy=queued=true;
    lx_os_wakeup(&queued);
}
int t733_join_local(uint64_t gen,unsigned index,const struct hakios_sta_join *j){
    if(!j)return EINVAL;
    lx_os_lock();
    int rc=join_ready(gen)?:index>=status.count?ENOENT:
           !same_ap(&data.entries[index],j)?ESTALE:
           !joinable(data.entries[index].frequency)?ENOTSUP:check_security(&data.entries[index],j);
    if(!rc)enqueue_locked(index,j);
    lx_os_unlock();
    return rc;
}
int t733_join_reported(uint64_t gen,unsigned reported,const struct hakios_sta_join *j,
                       struct t733_choices *choices){
    if(!choices)return EINVAL;
    *choices=(struct t733_choices){0};
    if(!j || !j->ssid_length || j->ssid_length>sizeof(j->ssid) || (j->bssid[0]&1))return EINVAL;
    bool pinned=nonempty(j->bssid,sizeof(j->bssid));
    lx_os_lock();
    int rc=join_ready(gen)?:!reported || reported>status.count?ESTALE:0;
    unsigned best=reported;
    for(unsigned i=0;!rc && i<reported;i++){
        const struct hakios_sta_bss *b=&data.entries[i];
        if(!same_name(b,j) || (pinned && memcmp(b->bssid,j->bssid,6)))continue;
        choices->matched++;
        if(!joinable(b->frequency)){choices->restricted++;continue;}
        int security=check_security(b,j);
        if(security==ENOTSUP)continue;
        if(security){rc=security;break;}
        choices->eligible++;
        if(best==reported || better(b,&data.entries[best]))best=i;
    }
    // Do not even inspect undelivered entries. A partial enumeration
    // cannot establish whether the selected BSSID is absent.
    if(!rc && best==reported)rc=choices->matched?ENOTSUP:reported<status.count?ESTALE:ENOENT;
    if(!rc)enqueue_locked(best,j);
    lx_os_unlock();
    return rc;
}
int t733_leave_local(void){
    lx_os_lock();
    // A disassociate from wifid must win over a queued or in-flight join.
    // The radio may already be executing join(). Do not race its leave()
    // or scrub selected here. The worker checks this flag before allowing
    // the channel and again before exposing the carrier to BSD.
    if(status.attached && !closing && !t733_driver_ending() && link_state.joining){
        link_state.cancel_requested=true;
        lx_os_unlock();
        return 0;
    }
    int rc=ready()?:!link_state.joined?ENOTCONN:0;
    if(!rc){
        ++link_state.sequence;
        link_state.leaving=true;
        status.busy=queued=true;
        lx_os_wakeup(&queued);
    }
    lx_os_unlock();
    return rc;
}
struct t733_join_info t733_join_status(void){
    struct t733_join_info result;
    t733_station_snapshot(NULL,&result);
    return result;
}
int t733_scan_channels(uint64_t generation,struct hakios_sta_channel *out,unsigned capacity,unsigned *count){
    if(!out || !count)return EINVAL;
    lx_os_lock();
    // A passive scan may still be filling its BSS array. Channel reads
    // only need its validated frequency list. Exclude power transitions,
    // association teardown, and failed or stale scans as before.
    int rc=(!status.attached || closing || t733_driver_ending())?ENXIO:
        (status.power_busy || link_state.leaving || link_state.joining)?EBUSY:
        (!status.powered || status.power_error)?ENETDOWN:
        generation!=status.generation?ESTALE:status.link_error?status.link_error:
        status.error?status.error:(!published_plan.count || published_plan.generation!=generation)?EBUSY:
        capacity<published_plan.count?EMSGSIZE:0;
    *count=rc?0:published_plan.count;
    if(*count){
        memcpy(out,published_plan.entries,*count*sizeof(*out));
        if(status.busy)++published_plan.reads_during_scan;
    }
    lx_os_unlock();
    return rc;
}

// configd and wifid may read the same association on different sockets.
// Each state callback fills its own buffer and takes lx_os_lock internally.
// Pin the interface until every callback is back. A queued operation sets
// busy (or detaches the station) under the same lock, closing admission.
static int current_error(uint64_t gen,uint64_t sequence){
    int rc=ready();
    if(rc)return rc;
    if(!link_state.joined || !radio.state)return ENXIO;
    if(status.generation!=gen || sequence!=link_state.sequence ||
       link_state.index>=status.count)return ESTALE;
    return 0;
}
int t733_station_current(uint64_t gen,uint64_t sequence,struct hakios_sta_state *out){
    if(!out)return EINVAL;
    memset(out,0,sizeof(*out));
    lx_os_lock();
    int rc=current_error(gen,sequence);
    if(!rc && state_readers==UINT32_MAX)rc=EOVERFLOW;
    if(!rc){
        ++state_readers;
        lx_os_unlock();
        radio.state(out);
        lx_os_lock();
        if(!--state_readers)lx_os_wakeup(&state_readers);
        rc=current_error(gen,sequence);
        if(!rc){
            const struct hakios_sta_bss *ap=&data.entries[link_state.index];
            const struct hakios_sta_bss *now=&out->bss;
            if(out->phase!=HAKIOS_STA_JOINED || memcmp(now->bssid,ap->bssid,6) ||
               now->ssid_length!=ap->ssid_length || memcmp(now->ssid,ap->ssid,ap->ssid_length) ||
               now->frequency!=ap->frequency || !valid(now) || !matches(now,link_state.security))rc=EPROTO;
        }
    }
    lx_os_unlock();
    if(rc)memset(out,0,sizeof(*out));
    return rc;
}

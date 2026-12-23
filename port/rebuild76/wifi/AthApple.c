// IO80211 socket requests on the T733, 21H461. No console path.
#include "AthApple.h"
#include "AthStation.h"
#include "AthController.h"
#include <sys/errno.h>
#include <string.h>
#include <stddef.h>
#ifdef KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/proc.h>
#include <sys/kern_event.h>
#include <sys/ubc.h>
#include <sys/codesign.h>
#include <IOKit/IOBSD.h>
#include <kern/kalloc.h>
static const char *platform_identity(void){
    proc_t p=current_proc();
    if(!p || !csproc_get_platform_binary(p))return NULL;
    return cs_identity_get(p);
}
#define entitled(name) IOCurrentTaskHasEntitlement(name)
#define allocate(n) kalloc_data((n),Z_WAITOK|Z_ZERO)
#define destroy(p,n) kfree_data((p),(n))
#else
#include <stdlib.h>
extern const char *platform_identity(void);
extern bool entitled(const char *);
extern int copyin(uint64_t,void *,size_t);
extern int copyout(const void *,uint64_t,size_t);
#define allocate(n) calloc(1,(n))
#define destroy(p,n) free(p)
#endif
enum t733_wifi_client t733_apple_client(void){
    const char *id=platform_identity();
    if(!id || !entitled("com.apple.wifi.manager-access"))return T733_WIFI_NONE;
    if(!strcmp(id,"com.apple.wifi.manager"))return T733_WIFI_MANAGER;
    if(!strcmp(id,"com.apple.configd") && entitled("com.apple.private.corewifi"))
        return T733_WIFI_CONFIG;
    return T733_WIFI_NONE;
}
static bool config_read(unsigned long cmd,const struct t733_apple_req *req){
    // On 21H461 the IPConfiguration plugin runs inside configd. The BSD
    // binding reads capabilities first. Limit subsequent reads to the
    // current association. Never grant scan results or a SET to this path.
    if(cmd!=T733_WIFI_GET || !req)return false;
    switch(req->type){
    case 12:case 1:case 9:case 2:return true;
    default:return false;
    }
}
struct channel {uint32_t version,number,flags;};
// 21H461 IO80211 CHANNELS_INFO. Separate columns have independent
// strides. The framework uses channel number and the 6 GHz marker to
// recover the band. Only the 20 MHz plans used by this board are exposed.
struct channel_info {
    uint8_t header[12];
    uint16_t count;
    uint8_t reserved[800];
    uint8_t number[400],indoor[400],dfs[400],passive[400],wide40[400],wide80[400];
    uint8_t unused[1602];
    uint32_t bitmap[400];
    uint8_t gap[400],six_ghz[400],trailer[2800];
};
_Static_assert(sizeof(struct channel_info)==10016 && offsetof(struct channel_info,count)==12 &&
               offsetof(struct channel_info,number)==814 && offsetof(struct channel_info,indoor)==1214 &&
               offsetof(struct channel_info,dfs)==1614 && offsetof(struct channel_info,passive)==2014 &&
               offsetof(struct channel_info,wide40)==2414 && offsetof(struct channel_info,wide80)==2814 &&
               offsetof(struct channel_info,bitmap)==4816 && offsetof(struct channel_info,six_ghz)==6816,
               "21H461 channel information");
struct result {
    uint32_t version;
    struct channel channel;
    uint16_t known;
    int16_t noise,snr,rssi;
    uint16_t interval,capability;
    uint8_t bssid[6],rate_count,pad;
    uint32_t rates[15];
    uint8_t length,ssid[32],unused[3];
    uint32_t age;
    uint16_t flags,ie_length;
    uint8_t elements[1024],reserved[64];
};
struct association {
    uint32_t version;
    uint16_t mode,lower,upper,pad;
    uint32_t length;
    uint8_t ssid[32],bssid[6],unused[2];
    uint32_t key_version,key_length,cipher;
    uint16_t flags,index;
    uint8_t key[64];
};
_Static_assert(sizeof(struct t733_apple_req)==40 && offsetof(struct t733_apple_req,address)==32,"IOCTL");
_Static_assert(sizeof(struct result)==1228 && offsetof(struct result,length)==96 &&
               offsetof(struct result,elements)==140,"21H461 results");
_Static_assert(sizeof(struct association)==136 && offsetof(struct association,key)==72 &&
               offsetof(struct association,mode)==4 && offsetof(struct association,lower)==6 &&
               offsetof(struct association,upper)==8 && offsetof(struct association,key_length)==60,"21H461 association prefix");
struct buffer {
    union {
        struct hakios_sta_bss bss;
        struct hakios_sta_state current;
    };
    struct hakios_sta_join join;
    union {
        struct association association;
        struct result result;
        struct {uint32_t version,count;struct channel list[401];uint32_t unused;} channels;
    };
};
static uint64_t generation;
static unsigned cursor,reported;
static bool changing, enumerating;
static struct t733_apple_stats stats;
// The last completed SET 20 fits in one atomic word. Preserve the entire
// errno plus four bytes for the stage and three bounded BSS counts.
_Static_assert(T733_BSS_MAX<=255 && T733_SEL_QUEUED<=255,"selection fields");
enum config_step { CFG_ALLOC=1,CFG_ATTACH,CFG_IDLE,CFG_BUSY,CFG_CURRENT,CFG_REPLY };
struct selection {unsigned stage,config;struct t733_choices choices;};
static uint64_t selection_result;
static uint64_t config_failure;
static uint32_t delivered_channels;
static void count_request(unsigned *field){
    __atomic_fetch_add(field,1,__ATOMIC_RELAXED);
}
struct t733_apple_stats t733_apple_stats(void){
#define STAT(k) .k=__atomic_load_n(&stats.k,__ATOMIC_RELAXED)
    uint64_t selection=__atomic_load_n(&selection_result,__ATOMIC_RELAXED);
    uint64_t failure=__atomic_load_n(&config_failure,__ATOMIC_RELAXED);
    uint32_t channels=__atomic_load_n(&delivered_channels,__ATOMIC_RELAXED);
    return (struct t733_apple_stats){
        STAT(denied),STAT(gets),STAT(sets),STAT(scans),STAT(results),
        STAT(joins),STAT(unsupported),STAT(last_unsupported),STAT(config_binds),STAT(config_reads),
        STAT(config_denied),STAT(config_failed),
        .config_failed_get=(uint8_t)(failure>>32),.config_error=(int32_t)failure,
        .config_step=(uint8_t)(failure>>40),STAT(config_idle),STAT(config_busy),
        STAT(get_property),STAT(set_property),STAT(other_get),STAT(other_set),
        STAT(last_other_get),STAT(last_other_set),
        STAT(channels_ok),STAT(channels_failed),STAT(channels_error),
        .channels_count=channels&255u,.channels_low=(channels>>8)&255u,.channels_passive=channels>>16,
        STAT(get_locale),STAT(set_locale),STAT(last_query),STAT(last_command),
        STAT(scan_connected),STAT(scan_busy),STAT(scan_off),STAT(scan_failed),STAT(scan_error),
        STAT(leave_failed),STAT(leave_error),STAT(power_on),STAT(power_off),STAT(power_failed),STAT(power_error),
        STAT(scan_events),STAT(join_events),STAT(link_events),STAT(power_events),
        STAT(post_ok),STAT(post_failed),STAT(post_error),
        STAT(attempts),STAT(leaves),STAT(last_unsupported_set),
        .selection_stage=(uint8_t)(selection>>32),.selection_error=(int32_t)selection,
        .matched=(uint8_t)(selection>>40),.eligible=(uint8_t)(selection>>48),
        .restricted=(uint8_t)(selection>>56)
    };
#undef STAT
}
static int write_data(struct t733_apple_req *req,const void *bytes,unsigned n){
    if(!req->address || req->size<n)return EMSGSIZE;
    return copyout(bytes,req->address,n);
}
static struct channel channel_for(unsigned f){
    return (struct channel){1,f<4000?(f-2407)/5:(f-5000)/5,2u|(f<4000?8u:16u)};
}
static struct channel planned_channel(const struct hakios_sta_channel *slot){
    struct channel c=channel_for(slot->frequency);
    if(!(slot->flags&HAKIOS_STA_CHANNEL_PASSIVE))c.flags|=128;
    return c;
}
static int channel_info_reply(struct t733_apple_req *req){
    // Same lock-protected plan as GET 27/254. A new scan, power change
    // or detach can invalidate a generation before the copy succeeds.
    if(!req->address || req->size!=sizeof(struct channel_info))return EINVAL;
    struct hakios_sta_channel slots[64];
    unsigned n=0,low=0,passive=0;
    const struct t733_scan_info scan=t733_scan_status();
    int rc=t733_scan_channels(scan.generation,slots,64,&n);
    if(rc || !n)return rc?rc:ENXIO;
    if(n>64)return EOVERFLOW;
    // Allocate only for the manager's GET 207, never on the kernel stack.
    struct channel_info *out=allocate(sizeof(*out));
    if(!out)return ENOMEM;
    out->count=(uint16_t)n;
    for(unsigned i=0;i<n;++i){
        const struct channel c=planned_channel(&slots[i]);
        if(!c.number || c.number>165 || (slots[i].flags&~HAKIOS_STA_CHANNEL_PASSIVE)){
            rc=EPROTO;
            break;
        }
        out->number[i]=(uint8_t)c.number;
        out->bitmap[i]=c.flags;
        out->passive[i]=(slots[i].flags&HAKIOS_STA_CHANNEL_PASSIVE)!=0;
        passive+=out->passive[i];
        low+=slots[i].frequency<4000;
    }
    if(!rc)rc=write_data(req,out,sizeof(*out));
    destroy(out,sizeof(*out));
    if(!rc)__atomic_store_n(&delivered_channels,n|(low<<8)|(passive<<16),__ATOMIC_RELAXED);
    return rc;
}
static int result(struct t733_apple_req *req,struct buffer *buf,const struct hakios_sta_bss *b){
    struct result *r=&buf->result;
    if(req->size!=sizeof(*r) || !req->address)return EINVAL;
    uint16_t room;
    int rc=copyin(req->address+offsetof(struct result,ie_length),&room,sizeof(room));
    if(rc)return rc;
    if(b->elements_length>room || b->elements_length>sizeof(r->elements))return EMSGSIZE;
    r->version=1;
    r->channel=channel_for(b->frequency);
    r->rssi=b->rssi;r->interval=b->beacon_interval;r->capability=b->capability;
    memcpy(r->bssid,b->bssid,6);
    r->length=b->ssid_length;memcpy(r->ssid,b->ssid,b->ssid_length);
    r->age=b->age_ms;r->ie_length=b->elements_length;
    memcpy(r->elements,b->elements,b->elements_length);
    for(unsigned i=0;i+2<=r->ie_length;){
        unsigned id=r->elements[i++],n=r->elements[i++];
        if(n>r->ie_length-i)return EPROTO;
        if(id==1 || id==50)for(unsigned j=0;j<n && r->rate_count<15;++j){
            unsigned rate=(r->elements[i+j]&127)/2;
            if(rate && rate<=54)r->rates[r->rate_count++]=rate;
        }
        i+=n;
    }
    return write_data(req,r,sizeof(*r));
}
static int join(struct t733_apple_req *req,struct buffer *buf,struct t733_scan_info s,struct selection *sel){
    unsigned *stage=&sel->stage;
    *stage=T733_SEL_FORMAT;
    if(req->size!=856 || !req->address)return EINVAL;
    *stage=T733_SEL_SCAN;
    if(s.busy)return EBUSY;
    if(!s.count)return ENOENT;
    // Select only from a scan actually read by this service. Never use
    // an entry from an earlier generation or an unreported cache entry.
    if(generation!=s.generation || !reported)return ESTALE;
    *stage=T733_SEL_FORMAT;
    struct association *a=&buf->association;
    int rc=copyin(req->address,a,sizeof(*a));
    if(rc)return rc;
    if(a->version!=1 || !a->length || a->length>32 || (a->bssid[0]&1))return EINVAL;
    struct hakios_sta_join *j=&buf->join;
    *stage=T733_SEL_AUTH;
    if(!a->key_length){
        // 21H461 initializes the key record to zero for ordinary open
        // system authentication. Never retry a protected request as open.
        if(a->mode>2 || a->lower!=1 || a->upper || a->cipher ||
           memcmp(a->key,(const uint8_t[64]){0},sizeof(a->key)))return ENOTSUP;
        j->security=HAKIOS_STA_OPEN;
    }else if(a->cipher==10 && a->key_length>=8 && a->key_length<=63){
        j->security=HAKIOS_STA_WPA2_PSK;
        j->passphrase_length=(uint8_t)a->key_length;
        memcpy(j->passphrase,a->key,a->key_length);
    }else if(a->cipher==6 && a->key_length==sizeof(j->pmk)){
        j->security=HAKIOS_STA_WPA2_PSK;
        memcpy(j->pmk,a->key,sizeof(j->pmk));
    }else return ENOTSUP;
    *stage=T733_SEL_LOOKUP;
    j->ssid_length=(uint8_t)a->length;
    memcpy(j->ssid,a->ssid,a->length);
    memcpy(j->bssid,a->bssid,6);
    rc=t733_join_reported(s.generation,reported,j,&sel->choices);
    if(!rc)*stage=T733_SEL_QUEUED;
    else if(sel->choices.matched || (rc!=ENOENT && rc!=ESTALE))*stage=T733_SEL_STATION;
    return rc;
}
static int dispatch(bool set,struct t733_apple_req *req,struct buffer *buf,struct selection *sel){
    struct t733_scan_info s;
    struct t733_join_info j;
    t733_station_snapshot(&s,&j);
    if(!s.attached){sel->config=CFG_ATTACH;return ENXIO;}
    if(set){
        if(req->type==19){
            uint32_t power[6]={};
            if(req->size!=sizeof(power) || !req->address)return EINVAL;
            int rc=copyin(req->address,power,sizeof(power));
            if(rc)return rc;
            if(power[0]!=1 || power[1]!=1 || power[2]>1)return EINVAL;
            rc=t733_station_power(power[2]!=0);
            if(!rc)count_request(power[2]?&stats.power_on:&stats.power_off);
            return rc;
        }
        if(!s.powered && !s.power_busy)return ENETDOWN;
        if(req->type==10){
            // Ignore requested names and active probes. The worker limits
            // every scan to the radio's allowed passive channels.
            uint32_t v=0;
            if(req->size!=5520 || !req->address)return EINVAL;
            int rc=copyin(req->address,&v,sizeof(v));
            return rc?rc:v==1?t733_scan_passive():EINVAL;
        }
        if(req->type==20)return join(req,buf,s,sel);
        if(req->type==22)return t733_leave_local();
        return EOPNOTSUPP;
    }
    switch(req->type){
    case 12:{
        const uint8_t caps[16]={12,64,2};
        sel->config=CFG_REPLY;
        return write_data(req,caps,sizeof(caps));
    }
    case 13:{
        const uint32_t state[2]={1,j.joined?4u:j.joining?2u:s.busy && !s.power_busy?1u:0u};
        req->value=(int32_t)state[1];
        if(!req->size && !req->address)return 0;
        return write_data(req,state,sizeof(state));
    }
    case 15:req->value=1;return 0;
    case 19:{
        const uint32_t power[6]={1,1,s.powered};
        return write_data(req,power,sizeof(power));
    }
    case 21:
        req->value=j.joined?1:j.joining?0:j.error==ETIMEDOUT?9:j.error?2:0;
        return 0;
    case 43:case 44:{
        static const char name[256]="T733 WCN6750 ath11k";
        return write_data(req,name,sizeof(name));
    }
    case 27:case 254:{
        struct hakios_sta_channel channels[64];
        unsigned n=0;
        int rc=t733_scan_channels(s.generation,channels,64,&n);
        if(rc || !n)return rc?rc:ENXIO;
        buf->channels.version=1;buf->channels.count=(unsigned)n;
        for(unsigned i=0;i<n;++i)buf->channels.list[i]=planned_channel(&channels[i]);
        return write_data(req,&buf->channels,sizeof(buf->channels));
    }
    case 11:{
        if(s.busy)return EBUSY;
        if(s.error)return s.error;
        if(generation!=s.generation){generation=s.generation;cursor=reported=0;}
        // A subsequent reader can enumerate this generation again. Keep
        // eligibility for selection independent of the enumeration cursor.
        if(cursor>=s.count){cursor=0;return EIO;}
        int rc=t733_scan_result(generation,cursor,&buf->bss);
        if(!rc)rc=result(req,buf,&buf->bss);
        if(!rc && ++cursor>reported)reported=cursor;
        return rc;
    }
    case 1:case 2:case 4:case 9:case 16:case 103:break;
    default:return EOPNOTSUPP;
    }
    if(!j.joined){sel->config=CFG_IDLE;return ENXIO;}
    if(s.busy){sel->config=CFG_BUSY;return ENXIO;}
    sel->config=CFG_CURRENT;
    int rc=t733_station_current(s.generation,j.sequence,&buf->current);
    if(rc)return rc;
    sel->config=CFG_REPLY;
    const struct hakios_sta_bss *b=&buf->current.bss;
    if(req->type==16){
        if(!b->rssi)return ENODATA;
        const int32_t strength[13]={1,1,0,b->rssi,0,0,0,b->rssi,b->rssi,0,0,0,b->rssi};
        return write_data(req,strength,sizeof(strength));
    }
    if(req->type==9)return write_data(req,b->bssid,6);
    if(req->type==1){
        rc=write_data(req,b->ssid,b->ssid_length);
        if(!rc)req->size=b->ssid_length;
        return rc;
    }
    if(req->type==2){
        const uint32_t auth[]={1,1,j.security==HAKIOS_STA_OPEN?0u:8u,0};
        return write_data(req,auth,sizeof(auth));
    }
    if(req->type==4){
        struct {uint32_t version;struct channel channel;} c={1,channel_for(b->frequency)};
        return write_data(req,&c,sizeof(c));
    }
    return result(req,buf,b);
}
static int ioctl_request(unsigned long command,void *arg,struct selection *sel){
    if(command!=T733_WIFI_GET && command!=T733_WIFI_SET)return EOPNOTSUPP;
    struct t733_apple_req *req=arg;
    const enum t733_wifi_client caller=t733_apple_client();
    if(caller==T733_WIFI_NONE || (caller==T733_WIFI_CONFIG && !config_read(command,req))){
        if(caller==T733_WIFI_CONFIG)count_request(&stats.config_denied);
        count_request(&stats.denied);
        return EPERM;
    }
    if(!req || memcmp(req->name,"en0",4) || req->address>UINT64_MAX-req->size)return EINVAL;
    enum t733_driver_phase phase=t733_driver_status().phase;
    if(t733_driver_ending() || (phase!=T733_SERVING &&
       !(phase==T733_PUBLISHING && command==T733_WIFI_GET)))return ENXIO;
    const bool set=command==T733_WIFI_SET;
    // XNU can dispatch configd and wifid concurrently. Only GET 11
    // advances the enumeration cursor. SET 20 depends on that cursor,
    // and scans and power changes can replace the entire generation.
    // SET 22 uses only the station lock. A pending read must not veto it.
    const bool list=set ? req->type!=22 : req->type==11;
    if(set && __atomic_exchange_n(&changing,true,__ATOMIC_ACQUIRE))return EBUSY;
    if(list && __atomic_exchange_n(&enumerating,true,__ATOMIC_ACQUIRE)){
        if(set)__atomic_store_n(&changing,false,__ATOMIC_RELEASE);
        return EBUSY;
    }
    const bool info=caller==T733_WIFI_MANAGER && !set && req->type==207;
    struct buffer *buf=info?NULL:allocate(sizeof(*buf));
    if(caller==T733_WIFI_MANAGER)count_request(set?&stats.sets:&stats.gets);
    sel->config=CFG_ALLOC;
    int error=info?channel_info_reply(req):buf?dispatch(set,req,buf,sel):ENOMEM;
    // Count only the authorized manager requests admitted to dispatch.
    // Accepted changes and asynchronous notifications are independent.
    if(error && set && req->type==10){
        count_request(error==EISCONN?&stats.scan_connected:error==EBUSY?&stats.scan_busy:
                      error==ENETDOWN?&stats.scan_off:&stats.scan_failed);
        __atomic_store_n(&stats.scan_error,error,__ATOMIC_RELAXED);
    }else if(error && set && req->type==22){
        count_request(&stats.leave_failed);
        __atomic_store_n(&stats.leave_error,error,__ATOMIC_RELAXED);
    }else if(error && set && req->type==19){
        count_request(&stats.power_failed);
        __atomic_store_n(&stats.power_error,error,__ATOMIC_RELAXED);
    }
    if(info){
        if(error)__atomic_store_n(&stats.channels_error,error,__ATOMIC_RELAXED);
        count_request(error?&stats.channels_failed:&stats.channels_ok);
    }
    if(error && caller==T733_WIFI_CONFIG){
        // One coherent GET, driver stage and errno. Never save user data.
        uint64_t failure=((uint64_t)sel->config<<40)|((uint64_t)(uint8_t)req->type<<32)|(uint32_t)error;
        __atomic_store_n(&config_failure,failure,__ATOMIC_RELAXED);
        if(sel->config==CFG_IDLE)count_request(&stats.config_idle);
        if(sel->config==CFG_BUSY)count_request(&stats.config_busy);
        count_request(&stats.config_failed);
    }
    if(error==EOPNOTSUPP){
        count_request(&stats.unsupported);
        // Type 383 is the property transport. Never examine its payload.
        if(req->type==383)count_request(set?&stats.set_property:&stats.get_property);
        else {
            count_request(set?&stats.other_set:&stats.other_get);
            if(req->type==51)count_request(set?&stats.set_locale:&stats.get_locale);
            else if(req->type>0 && req->type<=1024)
                __atomic_store_n(set?&stats.last_command:&stats.last_query,
                                 (unsigned)req->type,__ATOMIC_RELAXED);
            if(req->type>0 && req->type<=1024)
                __atomic_store_n(set?&stats.last_other_set:&stats.last_other_get,
                                 (unsigned)req->type,__ATOMIC_RELAXED);
        }
        if(req->type>0 && req->type<=1024){
            __atomic_store_n(&stats.last_unsupported,(unsigned)req->type,__ATOMIC_RELAXED);
            if(set)__atomic_store_n(&stats.last_unsupported_set,(unsigned)req->type,__ATOMIC_RELAXED);
        }
    }else if(!error && caller==T733_WIFI_CONFIG){
        count_request(req->type==12?&stats.config_binds:&stats.config_reads);
    }else if(!error){
        if(set && req->type==10)count_request(&stats.scans);
        if(!set && req->type==11)count_request(&stats.results);
        if(set && req->type==20)count_request(&stats.joins);
        if(set && req->type==22)count_request(&stats.leaves);
    }
    if(buf){
        volatile unsigned char *p=(volatile unsigned char *)buf;
        for(unsigned i=0;i<sizeof(*buf);i++)p[i]=0;
        destroy(buf,sizeof(*buf));
    }
    if(list)__atomic_store_n(&enumerating,false,__ATOMIC_RELEASE);
    if(set)__atomic_store_n(&changing,false,__ATOMIC_RELEASE);
    return error;
}
int t733_apple_ioctl(unsigned long command,void *arg){
    struct selection sel={.stage=T733_SEL_GATE};
    const struct t733_apple_req *req=arg;
    const bool attempt=command==T733_WIFI_SET && req && req->type==20;
    if(attempt)count_request(&stats.attempts);
    int rc=ioctl_request(command,arg,&sel);
    if(attempt){
        uint64_t value=((uint64_t)sel.choices.restricted<<56)|((uint64_t)sel.choices.eligible<<48)|
            ((uint64_t)sel.choices.matched<<40)|((uint64_t)sel.stage<<32)|(uint32_t)rc;
        __atomic_store_n(&selection_result,value,__ATOMIC_RELAXED);
    }
    return rc;
}
#ifdef KERNEL
static void post(unsigned code,void *data,unsigned length){
    char iface[16]="en0";
    struct kev_msg msg={.vendor_code=KEV_VENDOR_APPLE,.kev_class=KEV_IEEE80211_CLASS,
                        .kev_subclass=1,.event_code=code};
    msg.dv[0].data_ptr=iface;
    msg.dv[0].data_length=sizeof(iface);
    msg.dv[1].data_ptr=data;
    msg.dv[1].data_length=length;
    int error=kev_post_msg(&msg);
    if(error)__atomic_store_n(&stats.post_error,error,__ATOMIC_RELAXED);
    count_request(error?&stats.post_failed:&stats.post_ok);
}
#else
extern void post(unsigned,void *,unsigned);
#endif
void t733_apple_event(unsigned event,int status){
    if(t733_driver_ending() || t733_driver_status().phase!=T733_SERVING)return;
    if(event==HAKIOS_STA_POWER){count_request(&stats.power_events);post(1,NULL,0);}
    else if(event==HAKIOS_STA_SCAN_DONE){count_request(&stats.scan_events);post(10,NULL,0);}
    else if(event==HAKIOS_STA_JOIN_DONE){count_request(&stats.join_events);post(9,NULL,0);}
    else if(event==HAKIOS_STA_LINK){
        count_request(&stats.link_events);
        uint32_t info[8]={0};
        if(status!=1)info[0]=1;
        if(status!=0 && status!=1){info[4]=1;info[5]=4;}
        post(2,NULL,0);post(3,NULL,0);post(4,info,sizeof(info));
    }
}

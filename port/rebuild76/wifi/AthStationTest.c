#include "AthStation.h"
#include "AthNet.h"
void t733_net_quiesce(void){}
#ifndef T733_TEST_APPLE
bool t733_driver_ending(void){return false;}
#endif
#include <sys/hakios.lx.h>
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <string.h>
#include <unistd.h>
static pthread_t worker;
static atomic_ullong now_ns;
unsigned long long lx_os_nanoseconds(void){return atomic_load(&now_ns);}
static pthread_mutex_t mu=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv=PTHREAD_COND_INITIALIZER;
static bool fail;
static void (*entry)(void *);
static void *start(void *p){entry(p);return NULL;}
void lx_os_lock(void){assert(!pthread_mutex_lock(&mu));}
void lx_os_unlock(void){assert(!pthread_mutex_unlock(&mu));}
int lx_os_sleep(const void *a,unsigned long long t){
    assert(a && !t);return pthread_cond_wait(&cv,&mu);
}
void lx_os_wakeup(const void *a){assert(a && !pthread_cond_broadcast(&cv));}
int lx_os_thread(const char *name,void (*fn)(void *),void *arg){
    assert(name && fn);
    if(fail)return EAGAIN;
    entry=fn;
    return pthread_create(&worker,NULL,start,arg);
}
static atomic_uint mode,calls,confirmed;
int t733_net_confirm_link(void){
    assert(mode!=5 && mode!=6 && mode!=7);
    if(mode==9)return ENETDOWN;
    ++confirmed;
    return 0;
}
static atomic_bool hold,inside;
static unsigned channels(struct hakios_sta_channel *out,unsigned most){
    assert(most>=6);
    struct hakios_sta_channel demo[]={{5500,2},{2412,1},{2412,0},{5180,0},{2462,4},{5925,0}};
    memcpy(out,demo,sizeof(demo));
    return mode==1?1:mode==2?most+1:6;
}
static int scan(const struct hakios_sta_scan *s){
    assert(s->passive && !s->ssid_length && s->frequency_count==2 && !s->dwell_ms);
    assert(s->frequencies[0]==2412 && s->frequencies[1]==5180);
    ++calls;
    inside=true;
    while(hold)usleep(200);
    inside=false;
    return mode==3?ETIMEDOUT:0;
}
static void heard(void (*each)(const struct hakios_sta_bss *,void *),void *ctx){
    assert(!mode || mode==4);
    struct hakios_sta_bss b={.frequency=2412,.bssid={2},.rssi=-80,.ssid={'a',0,'z'},.ssid_length=3,
        .elements={0,3,'a',0,'z'},.elements_length=5};
    each(&b,ctx);
    b.rssi=-40;b.age_ms=17;each(&b,ctx);
    b.rssi=-50;each(&b,ctx);
    b.frequency=5180;b.bssid[5]=1;b.ssid_length=0;b.elements[1]=0;b.elements_length=2;
    each(&b,ctx);
    if(mode==4){
        for(unsigned i=2;i<T733_BSS_MAX+5;i++){b.bssid[5]=(uint8_t)i;each(&b,ctx);}
        return;
    }
    b.bssid[0]=1;each(&b,ctx);
    b.bssid[0]=2;b.ssid_length=33;each(&b,ctx);
    b.ssid_length=0;b.elements_length=1025;each(&b,ctx);
    b.elements_length=1;each(&b,ctx);
    b.elements_length=2;b.elements[1]=250;each(&b,ctx);
    b.elements[1]=0;b.elements[2]=0;b.elements[3]=0;b.elements_length=4;each(&b,ctx);
    b.elements_length=5;b.elements[2]=3;b.elements[3]=1;b.elements[4]=1;each(&b,ctx);
    b.elements[4]=36;b.elements_length=8;memcpy(b.elements+5,b.elements+2,3);each(&b,ctx);
    b.elements_length=4;b.elements[3]=0;each(&b,ctx);
    b.elements_length=2;b.frequency=5500;each(&b,ctx);
    each(NULL,ctx);
}
static struct t733_scan_info finish(void){
    while(t733_scan_status().busy)usleep(200);
    return t733_scan_status();
}
static void *stop(void *p){lx_os_station(NULL);return p;}
static atomic_uint joins,leaves;
static atomic_uint expected_bss=1;
static const struct hakios_sta_join *temporary;
static const struct hakios_sta_bss secure_ap={
    .frequency=5180,.bssid={2,0,0,0,0,1},.rssi=-55,.ssid={'d','e','m','o'},.ssid_length=4,
    .elements={0,4,'d','e','m','o',48,18,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2},
    .elements_length=26,.capability=17};
static const struct hakios_sta_bss open_ap={
    .frequency=5180,.bssid={2,0,0,0,0,1},.rssi=-55,.ssid={'d','e','m','o'},.ssid_length=4,
    .elements={0,4,'d','e','m','o',3,1,36,221,4,0,80,242,2},.elements_length=15,.capability=1};
static atomic_bool open_scan,joined_open,changed_protection;
static void open_heard(void (*each)(const struct hakios_sta_bss *,void *),void *ctx){
    struct hakios_sta_bss b=secure_ap;
    b.bssid[5]=0;
    each(&b,ctx);
    b=open_ap;
    each(&b,ctx);
    b.bssid[5]=2;b.frequency=2412;b.elements_length=6;
    each(&b,ctx);
    b=open_ap;b.bssid[5]=3;b.capability|=16;
    each(&b,ctx);
    b=secure_ap;b.bssid[5]=4;b.capability=1;
    each(&b,ctx);
    static const uint8_t bad[][6]={{221,4,0,80,242,1},{221,4,80,111,154,28},{221,4,80,111,154,18},
        {68,0},{244,1,0},{48,0},{221,3,0,80,242},{221,2,0,80},{255,0}};
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++){
        b=open_ap;b.bssid[5]=(uint8_t)(i+5);
        memcpy(b.elements+6,bad[i],sizeof(bad[i]));
        b.elements_length=8+bad[i][1];
        each(&b,ctx);
    }
}
static void secure_heard(void (*each)(const struct hakios_sta_bss *,void *),void *ctx){
    if(open_scan){open_heard(each,ctx);return;}
    struct hakios_sta_bss b=secure_ap;
    b.bssid[5]=0;b.rssi=-82;
    each(&b,ctx);
    b.bssid[5]=1;b.rssi=-55;
    if(mode==8)b.frequency=2412;
    each(&b,ctx);
    b.frequency=5180;
    b.bssid[5]=2;b.capability=0;each(&b,ctx);
    b.bssid[5]=3;b.capability=16;b.elements_length=6;each(&b,ctx);
}
static bool permitted(const struct hakios_sta_join *j,const struct hakios_sta_bss *b){
    return lx_os_join_channel_allowed(j,b->bssid,b->frequency,b->capability,b->elements,b->elements_length);
}
static int join(const struct hakios_sta_join *j){
    assert(j->bssid[5]==expected_bss && j->ssid_length==4);
    joined_open=j->security==HAKIOS_STA_OPEN;
    if(joined_open){
        assert(!j->passphrase_length && !memcmp(j->pmk,(uint8_t[32]){},32) &&
               !memcmp(j->passphrase,(uint8_t[64]){},64));
    }else{
        assert(j->security==HAKIOS_STA_WPA2_PSK);
        assert(j->passphrase_length==8 || (!j->passphrase_length && j->pmk[0]==99));
    }
    struct hakios_sta_bss b=joined_open?open_ap:secure_ap;
    b.bssid[5]=j->bssid[5];
    assert(permitted(j,&b));
    struct hakios_sta_bss other_mode=joined_open?secure_ap:open_ap;
    other_mode.bssid[5]=j->bssid[5];
    assert(!permitted(j,&other_mode));
    b.frequency=2412;assert(!permitted(j,&b));
    b.frequency=5200;assert(!permitted(j,&b));
    b.frequency=5180;b.bssid[5]^=1;assert(!permitted(j,&b));
    b.bssid[5]=j->bssid[5];b.elements[2]='x';assert(!permitted(j,&b));
    b.elements[2]='d';--b.elements_length;assert(!permitted(j,&b));
    b.elements_length=1025;assert(!permitted(j,&b));
    assert(!lx_os_join_channel_allowed(j,j->bssid,5180,1,NULL,6));
    struct hakios_sta_join other={};
    assert(!permitted(&other,joined_open?&open_ap:&secure_ap));
    temporary=j;
    ++joins;
    inside=true;
    while(hold)usleep(200);
    inside=false;
    return mode==5?EACCES:0;
}
static atomic_bool hold_state,reading;
static void state(struct hakios_sta_state *s){
    lx_os_lock();lx_os_unlock();
    if(hold_state && !atomic_exchange(&reading,true)){
        while(hold_state)usleep(100);
        reading=false;
    }
    s->bss=(joined_open!=changed_protection)?open_ap:secure_ap;
    s->bss.frequency=mode==7?5200:5180;s->bss.rssi=-41;
    s->phase=HAKIOS_STA_JOINED;
    s->bss.ssid_length=4;memcpy(s->bss.ssid,"demo",4);
    s->bss.bssid[0]=2;s->bss.bssid[5]=mode==6?0:expected_bss;
}
static int leave(void){++leaves;return 0;}
static void check_wiped(void){
    assert(temporary);
    for(unsigned i=0;i<sizeof(*temporary);++i)assert(!((const uint8_t *)temporary)[i]);
}
static atomic_uint ons,offs;
static atomic_int shutdown_error;
void t733_driver_stop(int err){assert(err);shutdown_error=err;}
static int power(bool on){
    assert(pthread_equal(pthread_self(),worker) && !inside);
    if(on){++ons;return mode==7?EIO:0;}
    ++offs;
    return mode==8?EIO:0;
}
static void *late_read(void *arg){
    (void)arg;
    struct hakios_sta_state out;
    uint64_t gen=t733_scan_status().generation,sequence=t733_join_status().sequence;
    assert(t733_station_current(gen,sequence,&out)==EBUSY);
    assert(!out.bss.ssid_length && !out.bss.rssi && !out.bss.bssid[0]);
    return NULL;
}
static const struct hakios_sta_join cancel_selection={
    .security=HAKIOS_STA_WPA2_PSK,.bssid={2,0,0,0,0,1},
    .ssid={'d','e','m','o'},.ssid_length=4,.pmk={99}};
static atomic_uint cancelled_events,link_events;
static void cancel_before_dispatch(unsigned event,int rc){
    if(event==HAKIOS_STA_SCAN_DONE){
        assert(!rc);
        // This callback runs on the station worker. It cannot dequeue
        // the request until both calls below have returned.
        assert(!t733_join_local(t733_scan_status().generation,1,&cancel_selection));
        assert(!t733_leave_local() && !t733_leave_local());
    }else if(event==HAKIOS_STA_JOIN_DONE){
        assert(rc==ECANCELED);
        ++cancelled_events;
    }else if(event==HAKIOS_STA_LINK)++link_events;
}
static void cancel_joins(void){
    const struct hakios_sta_ops ops={.power=power,.scan=scan,.channels=channels,.heard=secure_heard,
                                     .join=join,.state=state,.leave=leave};
    unsigned prior_joins=joins,prior_leaves=leaves,prior_confirmed=confirmed;
    mode=0;
    lx_os_station(&ops);
    t733_station_listen(cancel_before_dispatch);
    assert(!t733_scan_passive());
    while(cancelled_events<1)usleep(100);
    assert(!t733_join_status().joined && !link_events && joins==prior_joins && leaves==prior_leaves);
    uint64_t g=finish().generation;
    for(unsigned late=0;late<2;++late){
        hold=!late;
        hold_state=late;
        assert(!t733_join_local(g,1,&cancel_selection));
        while(!(late?reading:inside))usleep(100);
        assert(t733_join_status().joining && !t733_leave_local() && !t733_leave_local());
        assert(!permitted(temporary,&secure_ap));
        assert(t733_join_local(g,1,&cancel_selection)==EBUSY && t733_scan_passive()==EBUSY);
        hold=hold_state=false;
        while(cancelled_events<late+2)usleep(100);
        finish();check_wiped();
        assert(t733_join_status().error==ECANCELED && !t733_join_status().joined && !link_events);
        assert(confirmed==prior_confirmed && joins==prior_joins+late+1 && leaves==prior_leaves+late+1);
        assert(t733_leave_local()==ENOTCONN);
    }
    t733_station_listen(NULL);
    assert(!t733_join_local(g,1,&cancel_selection));
    finish();check_wiped();
    assert(t733_join_status().joined && confirmed==prior_confirmed+1 && !t733_leave_local());
    finish();
    assert(!t733_join_status().joined && !t733_join_status().error);
    lx_os_station(NULL);
    assert(!pthread_join(worker,NULL));
}
static void open_connections(void){
    const struct hakios_sta_ops ops={.scan=scan,.channels=channels,.heard=open_heard,
                                     .join=join,.state=state,.leave=leave};
    struct hakios_sta_join j={.security=HAKIOS_STA_OPEN,.bssid={2,0,0,0,0,1},
                              .ssid={'d','e','m','o'},.ssid_length=4};
    mode=0;
    lx_os_station(&ops);
    assert(!t733_scan_passive());
    struct t733_scan_info s=finish();
    const uint64_t g=s.generation;
    assert(s.count==14);
    unsigned before=joins,prior=confirmed;
    for(unsigned i=0;i<s.count;++i){
        if(i==1)continue;
        j.bssid[5]=i;
        assert(t733_join_local(g,i,&j)==ENOTSUP);
    }
    j.bssid[5]=1;
    j.security=-1;assert(t733_join_local(g,1,&j)==ENOTSUP);
    j.security=89;assert(t733_join_local(g,1,&j)==ENOTSUP);
    j.security=HAKIOS_STA_WPA2_PSK;j.pmk[0]=99;
    assert(t733_join_local(g,1,&j)==ENOTSUP);
    j.security=HAKIOS_STA_OPEN;
    assert(t733_join_local(g,1,&j)==EINVAL);
    j.pmk[0]=0;j.passphrase[63]=1;
    assert(t733_join_local(g,1,&j)==EINVAL);
    j.passphrase[63]=0;j.passphrase_length=1;
    assert(t733_join_local(g,1,&j)==EINVAL);
    j.passphrase_length=0;
    assert(t733_join_local(g-1,1,&j)==ESTALE && joins==before);
    changed_protection=true;
    assert(!t733_join_local(g,1,&j));finish();check_wiped();
    assert(!t733_join_status().joined && t733_join_status().error==EPROTO && confirmed==prior);
    changed_protection=false;
    assert(!t733_join_local(g,1,&j));finish();check_wiped();
    assert(t733_join_status().joined && t733_join_status().security==HAKIOS_STA_OPEN && confirmed==prior+1);
    struct hakios_sta_state out;
    uint64_t seq=t733_join_status().sequence;
    assert(!t733_station_current(g,seq,&out) && out.bss.capability==1);
    changed_protection=true;
    assert(t733_station_current(g,seq,&out)==EPROTO && !out.bss.ssid_length);
    changed_protection=false;
    assert(!t733_leave_local());finish();
    hold=true;
    assert(!t733_join_local(g,1,&j));
    while(!inside)usleep(100);
    assert(!t733_leave_local() && !permitted(temporary,&open_ap));
    hold=false;finish();check_wiped();
    assert(t733_join_status().error==ECANCELED && !t733_join_status().joined && confirmed==prior+1);
    lx_os_station(NULL);
    assert(!pthread_join(worker,NULL));
}
static void ranked_heard(void (*each)(const struct hakios_sta_bss *,void *),void *ctx){
    struct hakios_sta_bss b=open_ap;
    b.bssid[5]=0;b.rssi=-84;each(&b,ctx);
    b.bssid[5]=1;b.rssi=-41;b.age_ms=10;each(&b,ctx);
    b.bssid[5]=2;b.rssi=0;each(&b,ctx); // unknown
    b.bssid[5]=3;b.rssi=-41;b.age_ms=3;each(&b,ctx);
    b.bssid[5]=4;each(&b,ctx); // exact tie with #3
    b.bssid[5]=5;b.rssi=-10;b.frequency=2412;b.elements_length=6;each(&b,ctx);
    b=open_ap;b.bssid[5]=6;b.rssi=-9;b.elements[2]=b.ssid[0]='D';each(&b,ctx);
    b=secure_ap;b.bssid[5]=7;b.rssi=-21;each(&b,ctx);
    b.bssid[5]=8;b.rssi=-11;b.elements[25]=1;each(&b,ctx); // enterprise
    b.bssid[5]=9;b.elements[25]=8;each(&b,ctx); // SAE only
    b.bssid[5]=10;b.elements[25]=2;b.elements[20]=2;each(&b,ctx); // short AKM list
    b.bssid[5]=11;b.elements[20]=1;b.elements[7]=20;b.elements[26]=64;b.elements_length=28;each(&b,ctx);
    b=open_ap;b.bssid[5]=12;b.rssi=-18;each(&b,ctx);
}
static void ranked_connections(void){
    const struct hakios_sta_ops ops={.scan=scan,.channels=channels,.heard=ranked_heard,
                                     .join=join,.state=state,.leave=leave};
    struct hakios_sta_join j={.security=HAKIOS_STA_OPEN,.ssid={'d','e','m','o'},.ssid_length=4};
    struct t733_choices c;
    mode=0;
    lx_os_station(&ops);
    assert(!t733_scan_passive());
    struct t733_scan_info s=finish();
    assert(s.count==13 && !s.rejected);
    uint64_t g=s.generation;
    unsigned before=joins;
    assert(t733_join_reported(g-1,13,&j,&c)==ESTALE && !c.matched);
    assert(t733_join_reported(g,14,&j,&c)==ESTALE && !c.matched);
    assert(t733_join_reported(g,0,&j,&c)==ESTALE && !c.matched);
    j.ssid[1]=0;
    assert(t733_join_reported(g,13,&j,&c)==ENOENT && !c.matched);
    j.ssid[1]='e';j.bssid[0]=2;j.bssid[5]=12;
    assert(t733_join_reported(g,12,&j,&c)==ESTALE && !c.matched);
    j.bssid[5]=5;
    assert(t733_join_reported(g,13,&j,&c)==ENOTSUP && c.matched==1 && c.restricted==1);
    j.bssid[5]=7;
    assert(t733_join_reported(g,13,&j,&c)==ENOTSUP && c.matched==1 && !c.eligible && !c.restricted);
    j.bssid[5]=42;
    assert(t733_join_reported(g,13,&j,&c)==ENOENT && !c.matched);
    memset(j.bssid,0,6);
    j.pmk[0]=99;
    assert(t733_join_reported(g,13,&j,&c)==EINVAL && !c.eligible && joins==before);
    j.pmk[0]=0;
    const unsigned scenarios[][4]={{1,0,1,1},{3,1,3,3},{12,3,11,5},{13,12,12,6},{13,0,1,1},{13,7,12,1}};
    for(unsigned i=0;i<sizeof(scenarios)/sizeof(scenarios[0]);i++){
        const unsigned *row=scenarios[i];
        expected_bss=row[1];
        j.bssid[0]=i==4?2:0; // pin a weaker AP
        j.security=i==5?HAKIOS_STA_WPA2_PSK:HAKIOS_STA_OPEN;
        j.pmk[0]=i==5?99:0;
        assert(!t733_join_reported(g,row[0],&j,&c));
        finish();check_wiped();
        assert(c.matched==row[2] && c.eligible==row[3] && c.restricted==(i==2 || i==3 || i==5));
        assert(joins==before+i+1 && t733_join_status().joined && t733_join_status().index==expected_bss);
        assert(joined_open==(i!=5) && !j.bssid[5]);
        struct hakios_sta_state active;
        assert(!t733_station_current(g,t733_join_status().sequence,&active) && active.bss.bssid[5]==expected_bss);
        assert(!t733_leave_local());finish();
    }
    before=joins;mode=5;expected_bss=12;
    j.security=HAKIOS_STA_OPEN;j.pmk[0]=0;
    assert(!t733_join_reported(g,13,&j,&c));finish();check_wiped();
    assert(!t733_join_status().joined && t733_join_status().error==EACCES && joins==before+1);
    mode=0;expected_bss=1;
    lx_os_station(NULL);assert(!pthread_join(worker,NULL));
}
static void station_power(void){
    const struct hakios_sta_ops ops={.power=power,.scan=scan,.channels=channels,.heard=secure_heard,
                                     .join=join,.state=state,.leave=leave};
    lx_os_station(&ops);
    hold=true;
    assert(t733_scan_status().powered && !t733_scan_passive());
    while(!inside)usleep(100);
    assert(!t733_station_power(false) && !t733_station_power(false));
    assert(t733_station_power(true)==EBUSY && t733_scan_passive()==EBUSY && !offs);
    hold=false;
    struct t733_scan_info s=finish();
    assert(!s.powered && !s.count && offs==1 && t733_scan_passive()==ENETDOWN);
    mode=7;
    assert(!t733_station_power(true));
    s=finish();
    assert(!s.powered && s.power_error==EIO && offs==2 && ons==1);
    mode=0;
    assert(!t733_station_power(true) && finish().powered);
    assert(!t733_scan_passive());
    s=finish();
    assert(s.count==4);
    const struct hakios_sta_join j={.security=HAKIOS_STA_WPA2_PSK,.bssid={2,0,0,0,0,1},
        .ssid={'d','e','m','o'},.ssid_length=4,.pmk={99}};
    hold=true;
    assert(!t733_join_local(s.generation,1,&j));
    while(!inside)usleep(100);
    assert(!t733_station_power(false) && t733_scan_status().power_busy);
    hold=false;
    assert(!finish().powered && !t733_join_status().joined && offs==3);
    check_wiped();
    assert(!t733_station_power(true) && finish().powered && ons==3);
    assert(t733_join_local(s.generation,1,&j)==ESTALE);
    assert(!t733_scan_passive());
    s=finish();
    assert(!t733_join_local(s.generation,1,&j));
    finish();
    assert(t733_join_status().joined);
    struct hakios_sta_state out;
    uint64_t sequence=t733_join_status().sequence;
    assert(!t733_station_current(s.generation,sequence,&out) && out.bss.rssi==-41);
    assert(t733_station_current(s.generation,sequence-1,&out)==ESTALE && !out.bss.rssi);
    mode=6;
    assert(t733_station_current(s.generation,sequence,&out)==EPROTO && !out.bss.rssi);
    mode=0;
    pthread_t reader;
    hold_state=true;
    assert(!pthread_create(&reader,NULL,late_read,NULL));
    while(!reading)usleep(100);
    assert(!t733_station_current(s.generation,sequence,&out) && out.bss.rssi==-41);
    assert(!t733_station_power(false) && offs==3);
    hold_state=false;
    assert(!pthread_join(reader,NULL));
    s=finish();
    assert(!s.count && !s.powered && !t733_join_status().joined && offs==4);
    assert(!t733_station_power(false) && !t733_scan_status().busy && offs==4);
    mode=1;
    assert(!t733_station_power(true));
    s=finish();
    assert(!s.powered && !s.count && !s.channels && s.power_error==ENXIO && !shutdown_error);
    mode=0;
    assert(!t733_station_power(true) && finish().channels==2);
    mode=8;
    assert(!t733_station_power(false));
    s=finish();
    assert(shutdown_error==EIO && s.power_error==EIO && t733_scan_passive()==ENETDOWN);
    mode=0;
    lx_os_station(NULL);
    assert(!pthread_join(worker,NULL));
    assert(t733_station_power(true)==ENXIO);
}
static void local_connections(void){
    const struct hakios_sta_ops ops={.scan=scan,.channels=channels,.heard=secure_heard,
                                     .join=join,.state=state,.leave=leave};
    struct hakios_sta_join j={.security=HAKIOS_STA_WPA2_PSK,.bssid={2,0,0,0,0,1},
                              .ssid={'d','e','m','o'},.ssid_length=4};
    lx_os_station(&ops);
    assert(t733_leave_local()==ENOTCONN);
    assert(!t733_scan_passive());
    const struct t733_scan_info s=finish();
    uint64_t g=s.generation;
    assert(s.count==4 && !joins && !leaves);
    assert(t733_join_local(g,1,NULL)==EINVAL);
    assert(t733_join_local(g-1,1,&j)==ESTALE && t733_join_local(g,0,&j)==ESTALE);
    assert(t733_join_local(g,4,&j)==ENOENT && t733_join_local(g,1,&j)==EINVAL);
    for(unsigned i=2;i<=3;i++){
        j.bssid[5]=i;
        assert(t733_join_local(g,i,&j)==ENOTSUP);
    }
    j.bssid[5]=1;
    j.ssid[0]='x';assert(t733_join_local(g,1,&j)==ESTALE);j.ssid[0]='d';
    j.security=HAKIOS_STA_OPEN;assert(t733_join_local(g,1,&j)==ENOTSUP);j.security=HAKIOS_STA_WPA2_PSK;
    j.passphrase_length=7;assert(t733_join_local(g,1,&j)==EINVAL);
    j.passphrase_length=64;assert(t733_join_local(g,1,&j)==EINVAL);
    j.passphrase_length=8;memset(j.passphrase,'x',8);
    j.pmk[0]=99;assert(t733_join_local(g,1,&j)==EINVAL);j.pmk[0]=0;
    hold=true;
    assert(!t733_join_local(g,1,&j));
    while(!inside)usleep(200);
    assert(t733_join_status().joining && t733_scan_passive()==EBUSY);
    assert(t733_join_local(g,1,&j)==EBUSY);
    hold=false;finish();check_wiped();
    assert(t733_join_status().joined && joins==1 && !leaves);
    assert(t733_scan_passive()==EISCONN && t733_join_local(g,1,&j)==EISCONN);
    assert(!t733_leave_local());finish();
    assert(!t733_join_status().joined && !t733_join_status().error && leaves==1);
    j.passphrase_length=0;j.pmk[0]=99;
    for(mode=5;mode<=7;mode++){
        assert(!t733_join_local(g,1,&j));finish();check_wiped();
        assert(!t733_join_status().joined && t733_join_status().error==(mode==5?EACCES:EPROTO));
    }
    mode=9;
    assert(!t733_join_local(g,1,&j));finish();check_wiped();
    assert(!t733_join_status().joined && t733_join_status().error==ENETDOWN && confirmed==1);
    mode=8;
    assert(!t733_scan_passive());
    g=finish().generation;
    assert(t733_join_local(g,1,&j)==ENOTSUP);
    mode=0;
    assert(!t733_scan_passive());
    g=finish().generation;
    hold=true;
    assert(!t733_join_local(g,1,&j));
    while(!inside)usleep(200);
    lx_os_station_lost(ECONNRESET);
    hold=false;finish();check_wiped();
    assert(!t733_join_status().joined && t733_join_status().error==ECANCELED);
    assert(t733_join_local(g,1,&j)==ESTALE && !t733_scan_passive());
    g=finish().generation;hold=true;
    assert(!t733_join_local(g,1,&j));
    while(!inside)usleep(200);
    pthread_t detacher;
    assert(!pthread_create(&detacher,NULL,stop,NULL));
    while(t733_scan_status().attached)usleep(200);
    hold=false;
    assert(!pthread_join(detacher,NULL) && !pthread_join(worker,NULL));
    check_wiped();
    assert(joins==7 && leaves==7 && confirmed==1 && !t733_join_status().joined && t733_join_local(g,1,&j)==ENXIO);
}
#ifdef T733_TEST_APPLE
#include "AthAppleTest.inc"
#endif
int main(void){
    alarm(10);
    struct hakios_sta_ops ops={.scan=scan,.channels=channels,.heard=heard};
    struct hakios_sta_bss out={};
    assert(t733_scan_passive()==ENXIO);
    lx_os_station(&(struct hakios_sta_ops){0});
    assert(t733_scan_status().error==EINVAL);
    fail=true;lx_os_station(&ops);assert(t733_scan_status().error==EAGAIN);
    fail=false;lx_os_station(&ops);
    assert(!t733_scan_passive());
    struct t733_scan_info s=finish();
    assert(s.attached && !s.error && s.count==2 && s.channels==2 && s.rejected==11);
    assert(!t733_scan_result(s.generation,0,&out) && out.rssi==-40 && out.ssid[2]=='z');
    assert(!t733_scan_result(s.generation,1,&out) && !out.ssid_length && !out.ssid[2]);
    assert(t733_scan_result(s.generation,2,&out)==ENOENT && !out.frequency);
    // Measurement age includes time spent waiting for the local UI.
    assert(!t733_scan_result(s.generation,0,&out) && out.age_ms==17);
    now_ns=1999999;
    assert(!t733_scan_result(s.generation,0,&out) && out.age_ms==18);
    now_ns=23000000;
    assert(!t733_scan_result(s.generation,0,&out) && out.age_ms==40);
    assert(!t733_scan_result(s.generation,0,&out) && out.age_ms==40);
    now_ns=(UINT32_MAX-15ULL)*1000000;
    assert(!t733_scan_result(s.generation,0,&out) && out.age_ms==UINT32_MAX);
    for(mode=1;mode<=4;++mode){
        assert(!t733_scan_passive());
        assert(t733_scan_result(s.generation,0,&out)==ESTALE);
        s=finish();
        if(mode==4){
            assert(!s.error && s.count==T733_BSS_MAX && s.overflow==5);
            assert(!t733_scan_result(s.generation,0,&out) && out.age_ms==17);
        }
        else assert(!s.count && s.error==(mode==1?ENXIO:mode==2?EOVERFLOW:ETIMEDOUT));
    }
    assert(calls==3);
    mode=0;
    hold=true;
    assert(!t733_scan_passive());
    while(!inside)usleep(200);
    assert(t733_scan_passive()==EBUSY);
    assert(t733_scan_result(t733_scan_status().generation,0,&out)==EBUSY);
    lx_os_station_lost(ECONNRESET);
    hold=false;
    s=finish();
    assert(s.error==ECANCELED && s.link_error==ECONNRESET && !s.count);
    hold=true;
    assert(!t733_scan_passive());
    while(!inside)usleep(200);
    pthread_t detacher;
    assert(!pthread_create(&detacher,NULL,stop,NULL));
    while(t733_scan_status().attached)usleep(200);
    assert(t733_scan_passive()==ENXIO);
    hold=false;
    assert(!pthread_join(detacher,NULL) && !pthread_join(worker,NULL));
    assert(!t733_scan_status().busy && t733_scan_result(s.generation,0,&out)==ENXIO);
    lx_os_station(&ops);
    assert(!t733_scan_passive() && finish().count==2);
    lx_os_station(NULL);
    assert(!pthread_join(worker,NULL));
    local_connections();
    cancel_joins();
    station_power();
    open_connections();
    ranked_connections();
#ifdef T733_TEST_APPLE
    test_ioctls();
#endif
}

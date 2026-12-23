// Included by the pthread station test to exercise the real station worker.
#include "AthApple.h"
#include "AthController.h"
static bool privileged,ending,missing_manager,missing_core,wrong_id;
static _Thread_local bool config_client;
static atomic_uint posts[11];
static _Alignas(8) unsigned char io[5520];
static const uint64_t origin=0x10000;
static atomic_uint touched;
static atomic_bool hold_result,writing_result;
const char *platform_identity(void){
    if(!privileged)return NULL;
    if(wrong_id)return "com.apple.configd.other";
    return config_client?"com.apple.configd":"com.apple.wifi.manager";
}
bool entitled(const char *key){
    if(!strcmp(key,"com.apple.wifi.manager-access"))return !missing_manager;
    if(!strcmp(key,"com.apple.private.corewifi"))return config_client && !missing_core;
    return false;
}
bool t733_driver_ending(void){return ending;}
struct t733_driver_status t733_driver_status(void){
    return (struct t733_driver_status){.phase=T733_SERVING};
}
int copyin(uint64_t p,void *dest,size_t size){
    ++touched;
    if(size>sizeof(io) || p<origin || p-origin>sizeof(io)-size)return EFAULT;
    memcpy(dest,io+(p-origin),size);
    return 0;
}
int copyout(const void *src,uint64_t p,size_t size){
    ++touched;
    if(size>sizeof(io) || p<origin || p-origin>sizeof(io)-size)return EFAULT;
    if(p==origin+1024 && size==1228){
        writing_result=true;
        while(hold_result)usleep(100);
        writing_result=false;
    }
    memcpy(io+(p-origin),src,size);
    return 0;
}
void post(unsigned event,void *data,unsigned n){
    assert(event>0 && event<=10);
    if(event==4)assert(data && n==32 && ((unsigned *)data)[0]<=1);
    else assert(!data && !n);
    ++posts[event];
}
static void field(unsigned offset,unsigned value){memcpy(io+offset,&value,4);}
static unsigned readfield(unsigned offset){unsigned v;memcpy(&v,io+offset,4);return v;}
static void *config_snapshot(void *arg){
    config_client=true;
    struct t733_apple_req req={.name="en0",.type=9,.size=6,.address=origin+256};
    int *rc=arg;
    *rc=t733_apple_ioctl(T733_WIFI_GET,&req);
    return NULL;
}
static void *enumerate_result(void *arg){
    struct t733_apple_req req={.name="en0",.type=11,.size=1228,.address=origin+1024};
    int *rc=arg;
    *rc=t733_apple_ioctl(T733_WIFI_GET,&req);
    return NULL;
}
static void test_ioctls(void){
    const struct hakios_sta_ops ops={.power=power,.scan=scan,.channels=channels,.heard=secure_heard,
                                     .join=join,.state=state,.leave=leave};
    lx_os_station(&ops);
    t733_station_listen(t733_apple_event);
    struct t733_apple_req req={.name="en0",.type=10,.size=5520,.address=origin};
    assert(t733_apple_client()==T733_WIFI_NONE);
    assert(t733_apple_ioctl(T733_WIFI_SET,&req)==EPERM && !touched);
    privileged=true;ending=true;
    assert(t733_apple_client()==T733_WIFI_MANAGER);
    assert(t733_apple_ioctl(T733_WIFI_SET,&req)==ENXIO && !touched);
    ending=false;
    req.name[2]='1';assert(t733_apple_ioctl(T733_WIFI_SET,&req)==EINVAL && !touched);
    req.name[2]='0';req.size=5456;
    assert(t733_apple_ioctl(T733_WIFI_SET,&req)==EINVAL && !touched);
    req.size=5520;req.address=UINT64_MAX;
    assert(t733_apple_ioctl(T733_WIFI_SET,&req)==EINVAL && !touched);
    req.address=origin;field(0,1);
    assert(!t733_apple_ioctl(T733_WIFI_SET,&req));
    finish();while(posts[10]!=1)usleep(100);
    req.type=12;req.size=16;
    memset(io,0x7f,16);
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && (io[1]&64) && !io[15]);
    config_client=true;
    struct t733_apple_stats initial=t733_apple_stats();
    unsigned before=touched;
    for(unsigned n=0;n<4;n++){
        privileged=n!=0;wrong_id=n==1;missing_manager=n==2;missing_core=n==3;
        assert(t733_apple_client()==T733_WIFI_NONE);
        assert(t733_apple_ioctl(T733_WIFI_GET,&req)==EPERM && touched==before);
    }
    missing_core=false;
    assert(t733_apple_client()==T733_WIFI_CONFIG);
    for(int type=0;type<=1024;type++){
        req.type=type;
        assert(t733_apple_ioctl(T733_WIFI_SET,&req)==EPERM && touched==before);
        if(type!=1 && type!=2 && type!=9 && type!=12)
            assert(t733_apple_ioctl(T733_WIFI_GET,&req)==EPERM && touched==before);
    }
    for(int type=1;type<=9;type++){
        if(type!=1 && type!=2 && type!=9)continue;
        req.type=type;
        assert(t733_apple_ioctl(T733_WIFI_GET,&req)==ENXIO && touched==before);
    }
    req.type=12;
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && (io[1]&64));
    struct t733_apple_stats binding=t733_apple_stats();
    assert(binding.config_binds==1 && !binding.config_reads && binding.gets==initial.gets);
    assert(binding.config_denied==initial.config_denied+2046);
    assert(binding.config_failed==initial.config_failed+3);
    config_client=false;
    req.type=13;req.size=8;
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && readfield(0)==1 && !readfield(4));
    req.type=16;req.size=52;
    assert(t733_apple_ioctl(T733_WIFI_GET,&req)==ENXIO);
    req.type=20;req.size=856;assert(t733_apple_ioctl(T733_WIFI_SET,&req)==ESTALE);
    req.type=27;req.size=4824;
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && readfield(4)==2);
    assert(readfield(12)==1 && readfield(24)==36 && !(readfield(16)&128));
    now_ns+=35000000;
    req.type=11;req.size=1164;
    assert(t733_apple_ioctl(T733_WIFI_GET,&req)==EINVAL);
    req.size=1228;field(138,1);
    assert(t733_apple_ioctl(T733_WIFI_GET,&req)==EMSGSIZE);
    for(unsigned i=0;i<4;i++){
        field(138,1024);
        assert(!t733_apple_ioctl(T733_WIFI_GET,&req));
        assert(readfield(132)==35);
        assert(io[33]==i && io[96]==4 && !memcmp(io+97,"demo",4) && io[138]==(i==3?6:26) && !io[1227]);
    }
    assert(t733_apple_ioctl(T733_WIFI_GET,&req)==EIO);
    field(138,1024);
    now_ns+=12000000;
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && io[33]==0 && readfield(132)==47);
    memset(io,0,sizeof(io));field(0,1);field(12,4);memcpy(io+16,"demo",4);
    field(60,8);field(64,10);memset(io+72,'x',8);
    req.type=20;req.size=592;
    assert(t733_apple_ioctl(T733_WIFI_SET,&req)==EINVAL);
    req.size=856;
    // No BSSID: the restarted GET 11 enumeration still covers two PSK
    // candidates. Keep the stronger one through cancellation.
    field(60,255);
    assert(t733_apple_ioctl(T733_WIFI_SET,&req)==ENOTSUP);
    field(60,8);
    // Both 21H461 disassociation paths use SET 22. Neither the optional
    // reason nor a cancellation should cause an extra credentials copy.
    unsigned before_confirm=confirmed,before_leave=leaves;
    hold=true;
    assert(!t733_apple_ioctl(T733_WIFI_SET,&req));
    while(!inside)usleep(100);
    struct t733_apple_stats ranked=t733_apple_stats();
    assert(ranked.selection_stage==T733_SEL_QUEUED && ranked.matched==4 &&
           ranked.eligible==2 && !ranked.restricted && t733_join_status().index==1);
    struct t733_apple_req cancel={.name="en0",.type=22,.size=8,.address=origin};
    before=touched;
    config_client=true;
    assert(t733_apple_ioctl(T733_WIFI_SET,&cancel)==EPERM && !t733_join_status().cancel_requested);
    config_client=false;
    assert(!t733_apple_ioctl(T733_WIFI_SET,&cancel) && t733_join_status().cancel_requested);
    cancel.size=0;cancel.address=0;
    assert(!t733_apple_ioctl(T733_WIFI_SET,&cancel) && touched==before);
    hold=false;
    finish();check_wiped();
    while(!posts[9])usleep(100);
    assert(posts[9]==1 && !posts[4] && confirmed==before_confirm && leaves==before_leave+1);
    assert(!t733_join_status().joined && t733_join_status().error==ECANCELED);
    io[48]=2;io[53]=1;
    assert(!t733_apple_ioctl(T733_WIFI_SET,&req));
    assert(t733_apple_stats().matched==1 && t733_apple_stats().eligible==1);
    memset(io,0,sizeof(io));finish();check_wiped();
    while(posts[9]<2 || !posts[4])usleep(200);
    assert(posts[9]==2 && posts[4]==1 && confirmed==before_confirm+1);
    req.type=13;req.size=7;
    assert(t733_apple_ioctl(T733_WIFI_GET,&req)==EMSGSIZE);
    req.size=8;
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && readfield(0)==1 && readfield(4)==4 && req.value==4);
    req.type=16;req.size=52;
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && readfield(0)==1 && readfield(4)==1 &&
           !readfield(8) && (int32_t)readfield(12)==-41 && (int32_t)readfield(28)==-41 &&
           (int32_t)readfield(32)==-41 && (int32_t)readfield(48)==-41);
    req.type=103;req.size=1228;field(138,1024);
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && io[33]==1 && io[96]==4 &&
           !memcmp(io+97,"demo",4) && io[138]==26 && (int16_t)(io[22]|(io[23]<<8))==-41);
    req.type=21;req.size=0;
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && req.value==1);
    req.type=9;req.size=6;
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && io[0]==2 && io[5]==1);
    config_client=true;
    initial=t733_apple_stats();
    req.type=1;req.size=32;
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && req.size==4 && !memcmp(io,"demo",4));
    req.type=9;req.size=6;
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && io[0]==2 && io[5]==1);
    req.type=2;req.size=16;
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && readfield(0)==1 && readfield(8)==8);
    req.type=11;req.size=1228;
    assert(t733_apple_ioctl(T733_WIFI_GET,&req)==EPERM);
    req.type=22;req.size=0;
    assert(t733_apple_ioctl(T733_WIFI_SET,&req)==EPERM && t733_join_status().joined);
    binding=t733_apple_stats();
    assert(binding.config_binds==1 && binding.config_reads==3 && binding.gets==initial.gets);
    assert(binding.config_denied==initial.config_denied+2 && binding.config_failed==initial.config_failed);
    config_client=false;
    // Keep one GET 11 stalled in copyout. Another consumer may bind and
    // query the current association, but cannot move the cursor, select
    // from a partially delivered list, or replace it with a new scan.
    int result_rc=-1;
    pthread_t enumerator;
    hold_result=true;
    field(1024+138,1024);
    assert(!pthread_create(&enumerator,NULL,enumerate_result,&result_rc));
    while(!writing_result)usleep(100);
    before=touched;
    req.type=11;req.size=1228;
    assert(t733_apple_ioctl(T733_WIFI_GET,&req)==EBUSY);
    req.type=20;req.size=856;
    assert(t733_apple_ioctl(T733_WIFI_SET,&req)==EBUSY);
    req.type=10;req.size=5520;
    assert(t733_apple_ioctl(T733_WIFI_SET,&req)==EBUSY);
    req.type=19;req.size=24;
    assert(t733_apple_ioctl(T733_WIFI_SET,&req)==EBUSY && before==touched);
    config_client=true;
    req.type=12;req.size=16;
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && (io[1]&64));
    assert(t733_apple_stats().config_binds==binding.config_binds+1);
    config_client=false;
    // configd and wifid use distinct sockets. A pending request for the
    // old BSSID must not block a disconnect or publish it after teardown.
    int snapshot_rc=-1;
    pthread_t config_reader;
    hold_state=true;
    memset(io+256,0x5a,6);
    assert(!pthread_create(&config_reader,NULL,config_snapshot,&snapshot_rc));
    while(!reading)usleep(100);
    unsigned prior_leaves=leaves;
    req.type=22;req.size=0;
    assert(!t733_apple_ioctl(T733_WIFI_SET,&req));
    assert(t733_join_status().leaving && leaves==prior_leaves);
    hold_state=false;
    assert(!pthread_join(config_reader,NULL) && snapshot_rc==EBUSY);
    for(unsigned i=256;i<262;i++)assert(io[i]==0x5a);
    assert(t733_apple_stats().config_reads==binding.config_reads);
    finish();
    while(posts[4]<2)usleep(100);
    assert(!t733_join_status().joined && leaves==prior_leaves+1);
    hold_result=false;
    assert(!pthread_join(enumerator,NULL) && !result_rc && io[1024+33]==1);
    req.type=11;req.size=1228;field(138,1024);
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && io[33]==2);
    req.type=15;
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && req.value==1);
    req.type=19;req.size=24;
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && readfield(0)==1 && readfield(4)==1 && readfield(8)==1);
    req.size=23;
    assert(t733_apple_ioctl(T733_WIFI_SET,&req)==EINVAL);
    req.size=24;
    for(unsigned i=0;i<12;i+=4){
        field(i,2);
        assert(t733_apple_ioctl(T733_WIFI_SET,&req)==EINVAL);
        field(i,1);
    }
    field(8,0);
    assert(!t733_apple_ioctl(T733_WIFI_SET,&req));
    while(posts[1]!=1)usleep(100);
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && !readfield(8));
    req.type=10;req.size=5520;
    assert(t733_apple_ioctl(T733_WIFI_SET,&req)==ENETDOWN);
    req.type=19;req.size=24;field(8,1);
    assert(!t733_apple_ioctl(T733_WIFI_SET,&req));
    while(posts[1]!=2)usleep(100);
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && readfield(8)==1);
    assert(!t733_scan_status().count && !t733_join_status().joined);
    req.type=27;req.size=4824;
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && readfield(4)==2);
    assert(readfield(12)==1 && readfield(24)==36);
    req.type=10;req.size=5520;
    assert(!t733_apple_ioctl(T733_WIFI_SET,&req));
    while(posts[10]!=2)usleep(100);
    req.type=20;req.size=856;
    assert(t733_apple_ioctl(T733_WIFI_SET,&req)==ESTALE);
    assert(t733_apple_stats().selection_stage==T733_SEL_SCAN);
    open_scan=true;
    memset(io,0,sizeof(io));field(0,1);
    req.type=10;req.size=5520;
    assert(!t733_apple_ioctl(T733_WIFI_SET,&req));
    while(posts[10]!=3)usleep(100);
    // Only the protected BSS has been reported. The open one is still
    // private to the scan worker and may not yet be selected by BSSID.
    req.type=11;req.size=1228;field(138,1024);
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && io[33]==0);
    memset(io,0,sizeof(io));field(0,1);field(4,(1u<<16)|2);field(12,4);
    memcpy(io+16,"demo",4);io[48]=2;io[53]=1;
    req.type=20;req.size=856;
    assert(t733_apple_ioctl(T733_WIFI_SET,&req)==ESTALE);
    assert(t733_apple_stats().selection_stage==T733_SEL_LOOKUP);
    io[53]=0;
    assert(t733_apple_ioctl(T733_WIFI_SET,&req)==ENOTSUP);
    assert(t733_apple_stats().selection_stage==T733_SEL_STATION);
    io[48]=0;
    assert(t733_apple_ioctl(T733_WIFI_SET,&req)==ENOTSUP);
    assert(t733_apple_stats().matched==1 && !t733_apple_stats().eligible);
    req.type=11;req.size=1228;field(138,1024);
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && io[33]==1);
    memset(io,0,sizeof(io));field(0,1);field(4,(1u<<16)|2);field(12,4);
    memcpy(io+16,"demo",4);
    req.type=20;req.size=856;
    // A protected AP was delivered first. A zero BSSID may now resolve
    // to the delivered open AP only, ignoring all unreported entries.
    unsigned prior_attempts=t733_apple_stats().attempts;
    for(unsigned i=0;i<5;i++){
        unsigned offset=(unsigned[]){4,6,8,64,135}[i];
        unsigned saved=io[offset];io[offset]=3;
        assert(t733_apple_ioctl(T733_WIFI_SET,&req)==ENOTSUP);
        io[offset]=saved;
        struct t733_apple_stats latest=t733_apple_stats();
        assert(latest.selection_stage==T733_SEL_AUTH && latest.selection_error==ENOTSUP);
        assert(latest.attempts==prior_attempts+i+1);
    }
    assert(!t733_apple_ioctl(T733_WIFI_SET,&req));
    finish();check_wiped();
    while(posts[9]<3 || posts[4]<3)usleep(100);
    struct t733_apple_stats accepted=t733_apple_stats();
    assert(accepted.selection_stage==T733_SEL_QUEUED && !accepted.selection_error);
    assert(accepted.matched==2 && accepted.eligible==1 && !accepted.restricted);
    assert(t733_join_status().joined && joined_open);
    req.type=9;req.size=6;
    assert(!t733_apple_ioctl(T733_WIFI_GET,&req) && io[0]==2 && io[5]==1);
    req.type=2;req.size=16;
    for(unsigned i=0;i<2;i++){
        config_client=i;
        memset(io,0xff,16);
        assert(!t733_apple_ioctl(T733_WIFI_GET,&req));
        assert(readfield(0)==1 && readfield(4)==1 && !readfield(8) && !readfield(12));
    }
    config_client=false;
    req.type=22;req.size=0;
    assert(!t733_apple_ioctl(T733_WIFI_SET,&req));
    finish();
    while(posts[4]<4)usleep(100);
    assert(!t733_join_status().joined && t733_apple_stats().leaves==accepted.leaves+1);
    open_scan=false;
    t733_station_listen(NULL);lx_os_station(NULL);
    assert(!pthread_join(worker,NULL));
}

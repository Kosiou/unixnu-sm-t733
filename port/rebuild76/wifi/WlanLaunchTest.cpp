// Host-only replay of the dispatch and lease handoff. Never emulate a USB command.
#include <cassert>
#include <initializer_list>
#include <cstdio>
#include <cstring>
#include "AthBoard.h"
#include "WlanReservation.h"
#include "AthReturn.h"
static bool panicking, shutdownNow, return_pending, return_used;
static bool return_enabled,wlan_stream_ready,probe,failCreate;
static unsigned option,called,done,dispatched;
static bool get_system_inshutdown(){return shutdownNow;}
static bool PE_parse_boot_argn(const char *name,void *out,unsigned size){
    assert(size==sizeof(unsigned));
    if(!strcmp(name,"t733-wpss-probe"))return probe;
    assert(!strcmp(name,"t733-wlan"));
    *static_cast<unsigned *>(out)=option;return true;
}
using thread_t=int;
using wait_result_t=int;
#define __unused __attribute__((unused))
#define KERN_SUCCESS 0
static int current_thread(){return 1;}
static void thread_terminate(int t){assert(t==1);done++;}
static void thread_deallocate(int t){assert(t==1);}
static int kernel_thread_start(void (*fn)(void *,int),void *ptr,int *thread){
    if(failCreate)return -1;
    ++dispatched;
    *thread=1;fn(ptr,0);return 0;
}
#include "WlanDispatch.inc"
alignas(4096) static uint8_t mapping[4096];
static int state;
static bool owned(){return state!=4;}
bool t733_wlan_take_window(t733_wlan_window *out){
    *out={mapping+(state==3),owned};return state!=2;
}
static int t733_registry_address(unsigned char *out){
    out[0]=2;return state==1;
}
static int t733_registry_identity(const unsigned char *in){
    assert(in[0]==2);return state==6;
}
namespace t733::ath {
#include "WlanLaunch.inc"
bool runBoard(const Lease &l){
    ++called;
    assert(l.mapping==mapping && l.physical==0x15000000 && l.length==0x100000 && l.ownsContext());
    assert(!l.antenna && l.mac[0]==2 && !l.authorized());
    if(!t733_radio_claim())return false;
    assert(l.authorized());
    shutdownNow=true;assert(!l.authorized());shutdownNow=false;
    assert(t733_radio_request()==T733_RADIO_WAIT && !l.authorized());
    t733_radio_finish(true);
    return true;
}
}
void t733_wlan_run(){assert(!t733::ath::launchWlan());}
int main(int argc,char**){
    return_enabled=wlan_stream_ready=true;
    assert(!wlan_opt_in());
    option=2;assert(!wlan_opt_in());
    option=1;assert(wlan_opt_in());
    probe=true;assert(!wlan_opt_in());probe=false;
    for(bool *b:{&return_enabled,&wlan_stream_ready}){
        *b=false;assert(!wlan_opt_in());*b=true;
    }
    for(bool *b:{&panicking,&shutdownNow,&return_pending,&return_used,&failCreate}){
        *b=true;wlan_dispatch();*b=false;
        assert(!dispatched && !done);
    }
    for(int i:{1,2,3,4,6}){
        state=i;assert(t733::ath::launchWlan() && !called);
    }
    state=0;
    if(argc>1){
        assert(t733_radio_request()==T733_RADIO_SAFE);
        assert(t733::ath::launchWlan()==5 && !t733_radio_owned());
    }else{
        wlan_dispatch();
        assert(done==1 && dispatched==1 && called==1);
    }
    assert(t733_radio_request()==T733_RADIO_SAFE);
    puts("PASS USB gating, invalid lease, reader identity, cancellation and single worker");
}

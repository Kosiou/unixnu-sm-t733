// Host replay for station-fixture.py. No radio or real network input.
#include <sys/hakios.sta.h>
#include "AthDiagnostics.h"
extern void lx_os_tell(const char *);
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ETH_ALEN 6
#include "records.h"
enum { IEEE80211_STA_NOTEXIST,IEEE80211_STA_NONE,IEEE80211_STA_AUTH,
       IEEE80211_STA_ASSOC,IEEE80211_STA_AUTHORIZED };
enum { IEEE80211_CHAN_DISABLED=1,IEEE80211_CHAN_RADAR=2,IEEE80211_CHAN_NO_IR=4,
       IEEE80211_HT_CAP_SUP_WIDTH_20_40=2,IEEE80211_HT_CAP_SGI_40=64,NL80211_BAND_2GHZ=0 };
enum { IEEE80211_AC_BE,IEEE80211_AC_BK,IEEE80211_AC_VI,IEEE80211_AC_VO };
enum { LX_WPA_NOTHING,LX_WPA_KEYS,LX_WPA_BAD,LX_WPA_ANSWER,EAUTH=1001 };
struct ieee80211_supported_band {
    int n_bitrates;
    struct { unsigned bitrate; } bitrates[12];
    struct { unsigned ht_supported,cap,ampdu_factor,ampdu_density; uint8_t mcs[16]; } ht_cap;
    struct { unsigned vht_supported,cap; uint8_t vht_mcs[8]; } vht_cap;
};
struct linuxkpi_ieee80211_channel { unsigned center_freq,flags,band,max_power; };
struct channel_def { struct linuxkpi_ieee80211_channel *chan; unsigned center_freq1; };
struct channel_ctx { struct channel_def def,min_def; unsigned rx_chains_static,rx_chains_dynamic; };
struct ieee80211_hw { unsigned chanctx_data_size,sta_data_size; };
struct ieee80211_vif {
    uint8_t addr[6];
    struct {
        const uint8_t *bssid;
        unsigned beacon_int,assoc_capability,dtim_period,use_short_slot,use_short_preamble,basic_rates;
        struct { struct channel_def oper; } chanreq;
        struct channel_ctx *chanctx_conf;
    } bss_conf;
    struct { uint8_t ap_addr[6],ssid[32],ssid_len; unsigned aid; bool assoc; } cfg;
};
struct link { uint8_t addr[6]; void *sta; };
struct ieee80211_sta { struct link deflink,*link[1]; uint8_t addr[6]; unsigned aid; };
struct ieee80211_tx_queue_params { unsigned aifs,cw_min,cw_max,txop,acm; };
struct sk_buff { uint8_t data[368]; unsigned len; };
struct actions {
    int (*add_chanctx)(struct ieee80211_hw *,struct channel_ctx *);
    int (*assign_vif_chanctx)(struct ieee80211_hw *,struct ieee80211_vif *,void *,struct channel_ctx *);
    void (*unassign_vif_chanctx)(struct ieee80211_hw *,struct ieee80211_vif *,void *,struct channel_ctx *);
    void (*remove_chanctx)(struct ieee80211_hw *,struct channel_ctx *);
    void (*conf_tx)(struct ieee80211_hw *,struct ieee80211_vif *,int,unsigned,struct ieee80211_tx_queue_params *);
};
struct phy { struct ieee80211_supported_band *bands[2]; };
struct lx_radio {
    struct phy *wiphy;
    struct ieee80211_hw hw;
    struct ieee80211_vif *vif;
    const struct actions *ops;
    struct lx_heard heard[2];
    struct lx_target target;
    struct ieee80211_sta *sta;
    struct channel_ctx *channel;
    void *sta_memory,*pairwise_key,*group_key;
    uint8_t want[32],want_length,want_bssid[6],ba[8],rsn[24],answer_elements[128];
    unsigned width,heard_count,ba_asked,aid,answer_length,sent,sent_lost,received,received_group,rekeys;
    unsigned answer_status,eapol;
    int signal,handshake,answer,reached;
    unsigned long long joined_at;
    bool joined,target_fixed,wpa_active,wpa_receiving,beacon_missed;
    const char *handshake_why;
    struct {
        uint8_t pmk[32],own[6],peer[6],own_nonce[32],*rsn;
        unsigned rsn_length,group_index,group_length;
    } wpa;
};
enum fault { NONE,ADD_FAIL,BIND_FAIL,REFUSED,TIMEOUT,DROP,AUTHZ_FAIL,CHANGED };
static enum fault fault;
static unsigned sent_auth,sent_assoc,installs,handshakes,packets,adds,binds,approved;
static bool locked,linked,secure;
static struct linuxkpi_ieee80211_channel ch={.center_freq=5180,.band=1};
static const uint8_t no_network[6];
static void lx_os_lock(void){assert(!locked);locked=true;}
static void lx_os_unlock(void){assert(locked);locked=false;}
static void lx_os_net_link(int up){assert(!locked && linked!=!!up);linked=up;}
static int add(struct ieee80211_hw *hw,struct channel_ctx *ctx){
    assert(hw && ctx && !adds);
    if(fault==ADD_FAIL)return -EIO;
    adds++;return 0;
}
static int bind_ctx(struct ieee80211_hw *hw,struct ieee80211_vif *v,void *b,struct channel_ctx *c){
    assert(hw && v && b && c && adds==1 && !binds);
    if(fault==BIND_FAIL)return -EIO;
    binds++;return 0;
}
static void unbind_ctx(struct ieee80211_hw *hw,struct ieee80211_vif *v,void *b,struct channel_ctx *c){
    assert(hw && v && b && c && adds==1 && binds==1);binds--;
}
static void remove_ctx(struct ieee80211_hw *hw,struct channel_ctx *ctx){
    assert(hw && ctx && adds==1 && !binds);adds--;
}
static int station_state(struct lx_radio *r,int old,int next){
    assert(r->sta && (next==old+1 || next==old-1));
    if(next==IEEE80211_STA_ASSOC && old==IEEE80211_STA_AUTH && fault==DROP)r->answer=ANSWER_GONE;
    if(next==IEEE80211_STA_AUTHORIZED){
        assert(r->vif->cfg.assoc && installs==(secure?2:0));
        if(fault==AUTHZ_FAIL)return -EIO;
        ++approved;
    }
    return 0;
}
static int lx_os_join_channel_allowed(const struct hakios_sta_join *j,const uint8_t *a,
                                       unsigned f,unsigned cap,const uint8_t *ie,unsigned n){
    assert(!locked && !memcmp(j->bssid,a,6) && f==5180 && n>=6 && !memcmp(j->ssid,ie+2,4));
    return fault!=CHANGED && (!!(cap&16)==(j->security==HAKIOS_STA_WPA2_PSK));
}
static struct sk_buff *frame_new(struct lx_radio *r,unsigned n,uint8_t **p){
    static struct sk_buff skb;
    assert(r->sta && n<=sizeof(skb.data));
    memset(&skb,0,sizeof(skb));*p=skb.data;skb.len=n;return &skb;
}
static void frame_send(struct lx_radio *,struct sk_buff *);
static void *fake_key(int *ret){assert(secure);*ret=0;++installs;return &installs;}
#define INIT_WORK(...) ((void)0)
#define mutex_lock(...) ((void)0)
#define mutex_unlock(...) ((void)0)
#define cancel_work_sync(...) ((void)0)
#define lx_os_sleep(...) abort()
#define lx_os_wakeup(...) assert(locked)
#define lx_os_nanoseconds() 1ull
#define lx_pause_ms(...) ((void)0)
// Evaluate diagnostic arguments even when channel setup failed. A no-op
// macro would hide invalid reads in those error paths from the sanitizers.
static void lx_tell(const char *format,...){
    char text[512];
    va_list args;
    va_start(args,format);
    int n=vsnprintf(text,sizeof(text),format,args);
    va_end(args);
    assert(n>0 && (unsigned)n<sizeof(text));
    lx_os_tell(text);
    if(fault==ADD_FAIL || fault==BIND_FAIL)
        assert(!strstr(text,"the channel is taken"));
}
#define printf(...) ((void)0)
#define is_zero_ether_addr(a) (!memcmp(a,no_network,6))
#define linuxkpi_ieee80211_get_channel(w,f) ((f)==5180?&ch:NULL)
#define linuxkpi_ieee80211_channel_to_frequency(n,b) (5000u+5u*(n))
#define channel_of(f) (((f)-5000)/5)
#define station_up(r) 0
#define station_width(r,c,d) ((d)->chan=(c),(d)->center_freq1=(c)->center_freq)
#define station_abilities(...) ((void)0)
#define bss_changed(...) ((void)0)
#define roundup2(v,n) (((v)+(n)-1)&~((uintptr_t)(n)-1))
#define kzalloc(n,flags) calloc(1,(n))
#define kfree(v) free(v)
#define skb_trim(s,n) ((s)->len=(n))
#define answer_wait(r,t) ((r)->answer)
#define get_random_bytes(...) assert(secure)
#define lx_wpa_pmk(...) abort()
#define key_set(r,k,i,b,p) fake_key(p)
#define key_drop(r,k,b) (*(k)=NULL)
#define handshake_message(...) (++handshakes)
#define lx_os_net_input(...) (++packets)
#include "station.h"
#undef printf
static void frame_send(struct lx_radio *r,struct sk_buff *skb){
    const uint8_t *f=skb->data;
    assert(!memcmp(f+4,r->target.address,6) && !memcmp(f+16,r->target.address,6));
    if(f[0]==0xc0){assert(skb->len==26 && f[24]==3);return;}
    if(f[0]==0xb0){
        assert(skb->len==30 && !memcmp(f+24,(uint8_t[6]){0,0,1},6));
        ++sent_auth;r->answer=ANSWER_AUTHENTICATED;return;
    }
    assert(!f[0] && sent_auth && skb->len>=34 && f[24]==(secure?17:1));
    const uint8_t *ie=f+28;
    unsigned n=skb->len-28;
    assert(!memcmp(ie,"\0\4demo",6) && element(ie,n,1));
    assert(!!element(ie,n,48)==secure && r->wpa_active==secure);
    assert(r->wpa.rsn_length==(secure?22:0));
    ++sent_assoc;
    if(secure)r->handshake=LX_WPA_KEYS; // Only the outcome is simulated.
    r->answer=fault==REFUSED?ANSWER_REFUSED:fault==TIMEOUT?ANSWER_NONE:ANSWER_ASSOCIATED;
}
static void trial(bool protected,enum fault problem){
    secure=protected;fault=problem;
    sent_auth=sent_assoc=installs=handshakes=packets=approved=0;
    struct ieee80211_supported_band band={.n_bitrates=1,.bitrates={{60}}};
    struct phy phy={.bands={NULL,&band}};
    struct ieee80211_vif vif={};
    const struct actions ops={add,bind_ctx,unbind_ctx,remove_ctx,NULL};
    struct lx_radio r={.ops=&ops,.vif=&vif,.wiphy=&phy,.heard_count=1};
    struct hakios_sta_join j={.security=secure?HAKIOS_STA_WPA2_PSK:HAKIOS_STA_OPEN,
        .ssid={'d','e','m','o'},.ssid_length=4,.bssid={2,0,0,0,0,1}};
    if(secure)j.pmk[0]=99;
    struct lx_heard *h=&r.heard[0];
    *h=(struct lx_heard){.frequency=5180,.name_length=4,.capability=secure?17:1,
        .elements={0,4,'d','e','m','o',48,18,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2},
        .elements_length=secure?26:6};
    memcpy(h->name,j.ssid,4);memcpy(h->sender,j.bssid,6);
    struct t733_ath_counters start=t733_ath_diagnostics();
    int rc=station_join(&r,&j);
    struct t733_ath_counters end=t733_ath_diagnostics();
#define DELTA(k) (end.count[T733_ATH_##k]-start.count[T733_ATH_##k])
    assert(DELTA(CHANNEL_FAILED)==(fault==ADD_FAIL || fault==BIND_FAIL));
    assert(DELTA(CHANNEL)==!!sent_auth && DELTA(AUTH_OK)==!!sent_auth);
    assert(DELTA(ASSOC_OK)==(sent_assoc && fault!=REFUSED && fault!=TIMEOUT));
    assert(DELTA(ASSOC_REFUSED)==(fault==REFUSED) && DELTA(ASSOC_TIMEOUT)==(fault==TIMEOUT));
    assert(DELTA(AUTHORIZED)==(fault==NONE));
#undef DELTA
    if(fault==NONE){
        assert(!rc && linked && approved==1 && r.joined && sent_auth==1 && sent_assoc==1);
        assert(installs==(secure?2:0));
        struct sk_buff skb={.len=14};skb.data[12]=0x88;skb.data[13]=0x8e;
        ethernet_received(&r,&skb);
        assert(handshakes==secure && !packets);
        skb.data[12]=8;skb.data[13]=0;ethernet_received(&r,&skb);assert(packets==1);
        station_leave(&r);
        skb.data[12]=0x88;skb.data[13]=0x8e;ethernet_received(&r,&skb);
        assert(handshakes==secure && packets==1);
    }else{
        assert(!approved && rc==(fault==CHANGED?ENOTSUP:fault==TIMEOUT?ETIMEDOUT:
                                fault==REFUSED?ECONNREFUSED:fault==DROP?ECONNRESET:EIO));
        if(fault==TIMEOUT)assert(sent_assoc==3);
        if(fault==CHANGED || fault==ADD_FAIL || fault==BIND_FAIL)assert(!sent_auth && !sent_assoc);
    }
    assert(!r.joined && !r.sta && !r.channel && !r.sta_memory && !r.wpa_active && !r.wpa.rsn);
    assert(!vif.cfg.assoc && !vif.bss_conf.chanctx_conf && !locked && !linked && !adds && !binds);
}
int main(void){
    for(unsigned i=0;i<2;i++)
        for(unsigned failure=0;failure<=CHANGED;failure++)trial(i,(enum fault)failure);
    puts("PASS patched Scion station_join, request frames, EAPOL routing, authorization and failed join cleanup");
}

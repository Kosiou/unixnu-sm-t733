// Private WPSS27 observer. Use the original 26 sampler without its DMA worker.
// The only writes are the two format registers in the disabled, reserved CB10.
// No changes to SCTLR, ACTLR, tables, TLBs, stream routes or fault state.
#pragma once
#define T733_LATE_HOST
#include "UsbWlanLate.h"
#undef T733_LATE_HOST

struct t733_format {
    struct t733_late late;
    unsigned view,restored;
};
struct t733_format_image {
    uint32_t ctl,high,low,mair0,mair1;
    uint64_t root0,root1;
};
static bool t733_format_idle(const struct t733_wlan_window *w){
    return w->mapping==(volatile uint8_t *)u.smmu && w->owned && w->owned() &&
           !panicking && !get_system_inshutdown() &&
           !t733_usb_routes() && !(read_reg(u.smmu,0x8a000)&1) &&
           (read_reg(u.smmu,0x84000)&~0x1000u)==0xc00127 &&
           !(read_reg(u.smmu,0x8a058)&0xc00001feu) &&
           !(read_reg(u.smmu,0x8a7f4)&1) && !read_reg(u.smmu,0x48);
}
static bool t733_format_state(const struct t733_wlan_window *w,unsigned phase){
    return t733_format_idle(w) &&
           read_reg(u.smmu,0x1828)==(phase?1u:0u) &&
           read_reg(u.smmu,0x1028)==(phase==2?0x1f300u:0u);
}
static bool t733_format_same(const struct t733_format_image *a,const struct t733_format_image *b){
    return a->ctl==b->ctl && a->high==b->high && a->low==b->low &&
           a->mair0==b->mair0 && a->mair1==b->mair1 &&
           a->root0==b->root0 && a->root1==b->root1;
}
static bool t733_format_capture(const struct t733_wlan_window *w,unsigned phase,struct t733_format_image *out){
    if(!t733_format_state(w,phase))return false;
    for(unsigned pass=0;pass<2;++pass){
        struct t733_format_image x={0};
        x.ctl=read_reg(u.smmu,0x8a000);
        x.high=read_reg(u.smmu,0x8a010);
        x.low=read_reg(u.smmu,0x8a030);
        x.root0=t733_root_read(0x8a020);
        x.root1=t733_root_read(0x8a028);
        x.mair0=read_reg(u.smmu,0x8a038);
        x.mair1=read_reg(u.smmu,0x8a03c);
        if((x.ctl&1) || (pass && !t733_format_same(&x,out)))return false;
        *out=x;
    }
    return t733_format_state(w,phase);
}
static int t733_format_roundtrip(struct t733_format *f){
    struct t733_wlan_window w={0};
    struct t733_format_image saved={0},wide={0},full={0},check={0};
    const struct t733_owners *owner=&f->late.owners;
    const struct t733_snapshot *s=&owner->scan.first;
    if(owner->scan.samples!=3 || owner->enabled!=16 || !owner->display ||
       owner->layout!=312076 || owner->shape!=10066329 || s->cable!=0 ||
       return_pending || return_used || !t733_wlan_take_window(&w))return 27;
    if(!t733_format_capture(&w,0,&saved) || saved.ctl!=s->control[0] ||
       saved.root0!=s->root[0][0] || saved.root1!=s->root[0][1] ||
       saved.low!=owner->tcr[0])return 28;
    if(!t733_format_state(&w,0))return 29;
    write_reg(u.smmu,0x1828,1);
    int error=0;
    bool first=t733_format_capture(&w,1,&wide);
    if(!first)error=30;
    else if(!t733_format_state(&w,1))error=31;
    else{
        write_reg(u.smmu,0x1028,0x1f300);
        if(!t733_format_capture(&w,2,&full))error=32;
        else f->view=t733_root_shape(full.root0) | (t733_root_shape(full.root1)<<4);
        if(t733_format_state(&w,2))write_reg(u.smmu,0x1028,0);
        else if(!error)error=33;
    }
    // Only undo a known state. In particular never touch an unknown CBAR
    // or an active or routed context, even on an error path.
    if(t733_format_state(&w,1)){
        if(first && (!t733_format_capture(&w,1,&check) || !t733_format_same(&check,&wide)))error=34;
        if(t733_format_state(&w,1))write_reg(u.smmu,0x1828,0);
    }
    if(!t733_format_capture(&w,0,&check) || !t733_format_same(&check,&saved))return 35;
    f->restored=1;
    return error;
}
static int t733_format_check(bool *pending,struct t733_format *f,uint64_t now){
    int result=t733_late_check(pending,&f->late,now);
    if(result)return result;
    return t733_format_roundtrip(f);
}

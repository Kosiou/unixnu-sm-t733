// Private USB diagnostic only. Do not export table values or grant a mapping.
// All three candidates are outside the installed routes. Hold controller_owner
// throughout each snapshot. The board's USB and UFS allocators are finished.
#pragma once
#include "UsbRouteAudit.h"
extern int t733_cable_inputs(void);
struct t733_snapshot {
    uint64_t root[3][2];
    uint32_t control[3],attr[3],width[3];
    int cable;
};
struct t733_survey {
    struct t733_snapshot first;
    unsigned samples,classes,va64;
    uint64_t last;
};
#ifndef T733_SURVEY_HOST
static uint64_t t733_root_read(unsigned offset){
    uint64_t val=*(volatile uint64_t *)(u.smmu+offset);
    __asm__ volatile("dmb oshld" ::: "memory");
    return val;
}
#endif
static unsigned t733_snapshot_read(struct t733_snapshot *s){
    bool once=true;
    int err=t733_audit_once(&once);
    if(err)return err<0?11:(unsigned)err;
    for(unsigned i=0;i<3;i++){
        const unsigned index=T733_WLAN_BANK+i;
        const unsigned cb=(128+index)*4096;
        s->control[i]=read_reg(u.smmu,cb);
        if(s->control[i]&1)return 4;
        if(read_reg(u.smmu,cb+0x7f4)&1)return 5;
        if(read_reg(u.smmu,cb+0x58)&0xc00001feu)return 6;
        s->attr[i]=read_reg(u.smmu,0x1000+4*index);
        s->width[i]=read_reg(u.smmu,0x1800+4*index);
        for(unsigned j=0;j<2;j++){
            const unsigned off=cb+0x20+8*j;
            uint64_t root=t733_root_read(off);
            if(root!=t733_root_read(off))return 7;
            s->root[i][j]=root;
        }
        if(read_reg(u.smmu,cb)!=s->control[i] ||
           read_reg(u.smmu,0x1000+4*index)!=s->attr[i] ||
           read_reg(u.smmu,0x1800+4*index)!=s->width[i] ||
           (read_reg(u.smmu,cb+0x7f4)&1) ||
           (read_reg(u.smmu,cb+0x58)&0xc00001feu))return 7;
        if(read_reg(u.smmu,0x48))return 3;
    }
    s->cable=t733_cable_inputs();
    return t733_usb_routes();
}
static int t733_survey_check(bool *pending,struct t733_survey *o,uint64_t now){
    if(!*pending || panicking || !ready || !u.dtr || !u.configured ||
       u.failed || u.reconnect || return_pending)return -1;
    if(o->samples && now>=o->last && now-o->last<100000000)return -1;
    *pending=false;
    if(now<o->last)return 8;
    struct t733_snapshot cur={0};
    unsigned err=t733_snapshot_read(&cur);
    if(err)return (int)err;
    if(o->samples==0)o->first=cur;
    if(o->first.cable!=cur.cable)return 10;
    for(unsigned i=0;i<3;i++){
        if(o->first.control[i]!=cur.control[i] || o->first.attr[i]!=cur.attr[i] ||
           o->first.width[i]!=cur.width[i])return 7;
        o->va64|=(cur.width[i]&1u)<<i;
        for(unsigned j=0;j<2;j++){
            uint64_t v=cur.root[i][j];
            if(v!=o->first.root[i][j])return 7;
            // 0 empty, 1 upper 16 bits only, 2 low 48 bits present.
            // Even class 1 is never accepted as empty.
            unsigned code=!v?0:(v&0xffffffffffffULL)?2:1;
            o->classes|=code<<(4*i+2*j);
        }
    }
    o->last=now;
    if(++o->samples==3)return 0;
    *pending=true;
    return -1;
}

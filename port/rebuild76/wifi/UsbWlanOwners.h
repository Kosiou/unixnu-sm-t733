// WPSS25. On the original, post-USB 77-slot layout the only referenced
// banks are 0..7 and 9. CB8 was the old USB bank. No addresses are logged.
// Reading a nonzero root when translation is off never grants ownership.
#pragma once
#include "UsbWlanSurvey.h"
struct t733_owners {
    struct t733_survey scan;
    unsigned enabled,display,shape,layout;
    uint32_t controls[10],tcr[3];
};
static unsigned t733_root_shape(uint64_t value) {
    if (!value) return 0;
    if (value == ~(uint64_t)0) return 1;
    // Report evidence against a 36-bit, 4 KiB aligned table, not an address.
    unsigned bits=(value & 4095u ? 1:0) | (value & 0xfff000000000ULL ? 2:0);
    return 2 + bits + (value >> 48 ? 4:0);
}
static int t733_owners_check(bool *pending,struct t733_owners *o,uint64_t now) {
    struct t733_survey *s=&o->scan;
    unsigned prev=s->samples;
    int status=t733_survey_check(pending,s,now);
    if(status>0 || s->samples==prev)return status;
    *pending=false;
    if (s->first.cable<0 || s->first.cable>3)return 9;
    for(unsigned i=0;i<10;i++){
        unsigned off=(128+i)*4096;
        uint32_t control=read_reg(u.smmu,off);
        if(prev && o->controls[i]!=control)return 12;
        o->controls[i]=control;
        if(control&1)o->enabled|=1u<<i;
        // Inspect the two ASID fields only in the known, active DPU format.
        if(i==4 && (control&~0x1000u)==0xc00127 &&
           read_reg(u.smmu,0x1010)==0x1f300 && read_reg(u.smmu,0x1810)==1){
            uint64_t a=t733_root_read(off+32),b=t733_root_read(off+40);
            unsigned match=(a>>48)==5 && (b>>48)==5 &&
                (a&0x0000ffffffffffffULL) && !(a&4095) && !(b&0x0000ffffffffffffULL);
            if(a!=t733_root_read(off+32) || b!=t733_root_read(off+40) ||
               (prev && o->display!=match))return 13;
            o->display=match;
        } else if(i==4 && o->display)return 13;
        if(read_reg(u.smmu,off)!=control || read_reg(u.smmu,0x48))return 14;
    }
    unsigned layout=0,shape=0;
    for(unsigned i=0;i<3;i++){
        unsigned off=(128+T733_WLAN_BANK+i)*4096;
        uint32_t tcr=read_reg(u.smmu,off+48);
        if((prev && tcr!=o->tcr[i]) || read_reg(u.smmu,off+48)!=tcr ||
           read_reg(u.smmu,off)!=s->first.control[i] || read_reg(u.smmu,0x48))return 15;
        o->tcr[i]=tcr;
        unsigned type=(s->first.attr[i]>>16)&3;
        unsigned flags=type | (tcr?4:0) | (s->first.control[i]?8:0) |
             (s->first.attr[i]&~0x30000u?16:0) | (s->first.width[i]?32:0);
        layout|=flags<<(6*i);
        for(unsigned j=0;j<2;j++){
            uint64_t v=s->first.root[i][j];
            shape|=t733_root_shape(v)<<(8*i+4*j);
            if(v==s->first.root[0][0])layout|=1u<<(18+2*i+j);
        }
    }
    o->shape=shape;
    o->layout=layout;
    unsigned err=t733_usb_routes();
    if(err)return (int)err;
    *pending=status<0;
    return status;
}

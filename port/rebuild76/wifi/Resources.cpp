// AOP command database. Report resource addresses and ARC selectors only, no votes.
#include "Link.h"
namespace t733 {
namespace {
using View=const volatile uint8_t *;
uint32_t half(View p) { return p[0] | uint32_t(p[1])<<8; }
uint32_t word(View p) { return half(p) | half(p+2)<<16; }
bool named(View p,const char *name) {
    for(unsigned i=0;i<7;++i) if(p[i]!=uint8_t(name[i])) return false;
    return !p[7];
}
}
DbResult arcResources(View mem,uint32_t size,Resources &out) {
    out={};
    using R=DbResult;
    constexpr uint32_t data=144;
    if (!mem || size!=0x20000 || word(mem+4)!=0x0c0330db) return R::Invalid;
    Resources r{};
    for (unsigned i=0;i<8;++i) {
        View h=mem+8+16*i;
        if (half(h)!=3) continue;
        uint32_t start=data+half(h+2), aux=data+half(h+4), count=half(h+6);
        if (count>(size-start)/24) return R::Table;
        for(unsigned j=0;j<count;++j) {
            View e=mem+start+j*24;
            Arc *a=named(e,"cx.lvl")?&r.cx:named(e,"mx.lvl")?&r.mx:named(e,"xo.lvl")?&r.xo:nullptr;
            if (!a) continue;
            uint32_t addr=word(e+16);
            if (a->addr || ((addr>>16)&7)!=3) return R::Entry;
            a->addr=addr;
            if (a==&r.xo) { a->level=3; continue; }
            uint32_t len=half(e+20), base=aux+half(e+22);
            if (!len || len>32 || len%2 || base>size || len>size-base) return R::Entry;
            bool found=false;
            for (unsigned k=0;k<len;k+=2) {
                uint32_t level=half(mem+base+k);
                if (k && !level) break;
                if (level>=384) { a->level=k/2; found=true; break; }
            }
            if (!found) return R::Level;
        }
    }
    if (!r.cx.addr || !r.mx.addr || !r.xo.addr) return R::Missing;
    if (r.cx.addr==r.mx.addr || r.cx.addr==r.xo.addr || r.mx.addr==r.xo.addr) return R::Entry;
    out=r;
    return R::Ok;
}
}

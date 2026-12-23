// AOP CMD DB VRM records are diagnostic only. No register access via these addresses.
#pragma once
#include "Link.h"
namespace t733 {
struct WlanResources {
    uint32_t xo=0,cx=0,rf=0;
#if WPSS_VERSION >= 13
#if WPSS_VERSION >= 15
    unsigned repeated=0;
#endif
    unsigned groups=0,vrmCount=0,found=0,bad=0,smps=0;
#endif
    bool read(const volatile uint8_t *p,uint32_t bytes){
#if WPSS_VERSION >= 13
        *this={};
#endif
        if(!p || bytes!=0x20000)return false;
        auto u16=[p](unsigned pos){return uint32_t(p[pos])|(uint32_t(p[pos+1])<<8);};
        auto u32=[&](unsigned pos){return u16(pos)|(u16(pos+2)<<16);};
        if(u32(4)!=0x0c0330db)return false;
        WlanResources out{};
        for(unsigned h=8;h<136;h+=16){
#if WPSS_VERSION >= 13
            // cmd_db_get_header looks up all populated groups by exact name.
            if(!u16(h))break;
            ++groups;
            if(u16(h)==4)vrmCount+=u16(h+6);
#else
            if(u16(h)!=4)continue;
#endif
            unsigned e=144+u16(h+2),count=u16(h+6);
            if(count>(bytes-e)/24)return false;
            for(;count;--count,e+=24){
                if(u32(e)!=0x62706d73)continue;
                unsigned n=u32(e+4);
#if WPSS_VERSION >= 13
                if(n>='1' && n<='9')smps|=1u<<(n-'0');
#endif
                uint32_t *slot=n=='1'?&out.xo:n=='7'?&out.cx:n=='8'?&out.rf:nullptr;
                if(!slot)continue;
                unsigned a=u32(e+16);
#if WPSS_VERSION >= 13
                const unsigned bit=n=='1'?1:n=='7'?2:4;
#if WPSS_VERSION >= 15
                // The T733 table contains two entries for each WLAN rail.
                // Collapse only identical bindings. A conflict stays fatal.
                if(u16(h)!=4 || ((a>>16)&7)!=4 || (a&3) ||
                   ((found&bit) && *slot!=a))bad|=bit;
                if((found&bit) && !(bad&bit))repeated|=bit;
#else
                if((found&bit) || ((a>>16)&7)!=4 || (a&3))bad|=bit;
#endif
                found|=bit;
                if(bad&bit)continue;
#else
                if(*slot || ((a>>16)&7)!=4 || (a&3))return false;
#endif
                *slot=a;
            }
        }
        if(!out.xo || !out.cx || !out.rf || out.cx==out.xo || out.rf==out.cx || out.rf==out.xo)return false;
#if WPSS_VERSION >= 13
        if(bad)return false;
#endif
        xo=out.xo;cx=out.cx;rf=out.rf;return true;
    }
};
}

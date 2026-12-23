// Read-only CMD DB audit for WPSS14. No address in this report is used for I/O.
#pragma once
#include <stdint.h>
namespace t733 {
struct VrmAudit {
    struct Record { unsigned rail,group,index,address; };
    Record rows[16]{};
    unsigned groups=0,entries=0,count=0,seen=0,dup=0,groupMismatch=0,
             typeMismatch=0,unaligned=0,alias=0;
    bool read(const volatile uint8_t *p,unsigned size) {
        *this={};
        if(!p || size!=0x20000)return false;
        auto half=[&](unsigned n){return unsigned(p[n])|(unsigned(p[n+1])<<8);};
        auto word=[&](unsigned n){return half(n)|(half(n+2)<<16);};
        if(word(4)!=0x0c0330db)return false;
        for(unsigned h=8;h<136 && half(h);h+=16){
            const unsigned group=half(h),n=half(h+6),base=144+half(h+2);
            if(n>(size-base)/24)return false;
            ++groups;
            if(group==4)entries+=n;
            for(unsigned i=0;i<n;++i){
                const unsigned e=base+i*24;
                if(word(e)!=0x62706d73)continue;
                const unsigned r=word(e+4)-'0';
                if(r<1 || r>9)continue;
                if(count>=16)return false;
                const unsigned a=word(e+16),bit=1u<<r;
                if(seen&bit)dup|=bit;
                seen|=bit;
                if(group!=4)groupMismatch|=bit;
                if(((a>>16)&7)!=4)typeMismatch|=bit;
                if(a&3)unaligned|=bit;
                for(unsigned j=0;j<count;++j)
                    if(rows[j].address==a)alias|=bit|(1u<<rows[j].rail);
                rows[count++]={r,group,i,a};
            }
        }
        return groups && count;
    }
};
}

// Samsung icnss2/power.c icnss_update_cpr_info. Only inspect the address
// and matching data words. No software vote, no write to the shared TCS.
#pragma once
namespace t733 {
struct CprTable {
    static constexpr unsigned base=0x0b2e5510, span=0x5c0;
    unsigned hits=0, peak=0, offset=0, ties=0;
    bool stable=false;
    template<class Read> bool inspect(Read read, unsigned bytes, unsigned addr) {
        *this={};
        if(bytes!=span || addr!=0x40100)return false;
        unsigned addresses[40]{}, values[40]{};
        for(unsigned pass=0;pass<2;++pass){
            for(unsigned i=0;i<40;++i){
                const unsigned off=i/5*0xc8+i%5*0x10;
                if(off+8>span)return false;
                const unsigned a=read(off);
                if(pass && a!=addresses[i])return false;
                addresses[i]=a;
                if(a!=addr)continue;
                const unsigned value=read(off+4);
                if(pass){
                    if(value!=values[i])return false;
                    continue;
                }
                values[i]=value;
                ++hits;
                if(value>peak){peak=value;offset=off+4;ties=1;}
                else if(value && value==peak)++ties;
            }
        }
        stable=true;
        return hits && peak && ties==1;
    }
};
}

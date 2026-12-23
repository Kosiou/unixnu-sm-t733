#pragma once
#include <stdint.h>
#include "RouteLayout.h"

namespace t733::ath {
// Only evaluated under the exclusive lease and after checking all 77
// routes. Inspect the old USB context as well as the routed peers.
// Restrict this driver to the known display profile. The presence of
// an unrecognized active translator blocks WLAN even if its ID differs.
template<class Bus> bool peersKnown(Bus &bus){
    static_assert(T733_WLAN_BANK==10 && T733_WLAN_SLOT==9);
    if(!bus.owned())return false;
    constexpr unsigned display=(128+4)*4096;
    uint64_t base=0;
    for(unsigned pass=0;pass<2;++pass){
        for(unsigned i=0;i<10;++i){
            const auto control=bus.read((128+i)*4096);
            if(i!=4){
                if(control&1)return false;
                continue;
            }
            if((control&~0x1000u)!=0xc00127 || bus.read(0x1010)!=0x1f300 ||
               bus.read(0x1810)!=1)return false;
            const uint64_t low=bus.read64(display+32);
            const uint64_t high=bus.read64(display+40);
            constexpr uint64_t mask=(1ULL<<48)-1;
            if((low>>48)!=5 || high!=(5ULL<<48) || !(low&mask) ||
               (low&4095) || (low&mask)>=(1ULL<<36) ||
               (pass && base!=low) || bus.read(display)!=control)return false;
            base=low;
        }
        if(!bus.owned() || bus.read(0x48))return false;
    }
    return bus.owned();
}
}

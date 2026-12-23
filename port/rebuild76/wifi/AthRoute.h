#pragma once
#include "RouteLayout.h"
namespace t733::ath {
// A table match is necessary but never grants ownership of a bank.
// Read the same application SMMU registers already recorded by DPU.
// No address translation, mapping or write operations are performed here.
struct Routes {
    static constexpr unsigned entries=T733_ROUTE_COUNT;
    static constexpr unsigned candidate=T733_WLAN_SLOT,context=T733_WLAN_BANK;
    enum class Stage { BeforeUsb, AfterUsb, Staged, Attached };
    static bool match(unsigned slot,uint32_t smr,uint32_t s2cr,Stage stage){
        if(stage==Stage::Staged && slot==candidate)return !smr && s2cr==context;
        if(stage==Stage::Attached && slot==candidate)
            return smr==0x80011c00 && s2cr==context;
        return t733_base_route(slot,smr,s2cr,stage!=Stage::BeforeUsb);
    }
    template<class Read> static bool check(Read read,Stage stage){
        if(stage!=Stage::BeforeUsb && stage!=Stage::AfterUsb && stage!=Stage::Staged && stage!=Stage::Attached)return false;
        for(unsigned pass=0;pass<2;++pass){
            if(read(0x20)!=0x4c017e4d || read(0x24)!=0x6000003d ||
               read(0x28)!=0x5111 || (read(0)&0x409)!=0x400 || read(0x48))return false;
            for(unsigned i=0;i<entries;++i){
                const auto smr=read(0x800+4*i);
                const auto route=read(0xc00+4*i);
                if(!match(i,smr,route,stage))return false;
            }
        }
        return true;
    }
};
}

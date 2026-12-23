// Only for the boot-long reservation in the T733 private board. A reset
// image is NOT a saved mapping. Never replay it or interpret its TTBRs.
// Establish a disabled S1 baseline before handing off to WlanContext.
#pragma once
#include "AthSmmu.h"
namespace t733::ath {
class ColdBank {
    static constexpr unsigned cb=(128+Routes::context)*4096;
    static constexpr unsigned regs[]={cb,0x1828,0x1028,cb+16,cb+48,cb+32,cb+40,cb+56,cb+60};
    // WPSS28 observed both TBI bits read back set. Keep the original
    // write word, require an exact match to the live, active display.
    static constexpr uint32_t normal[]={0,1,0x1f300,0x38071,0x80802520,0,0,0x44,0};
    static_assert(Routes::context==10 && Routes::candidate==9);
    uint64_t prior[9]{};
    bool used=false;
    template<class B> static uint64_t get(B &b,unsigned i){
        return i==5 || i==6 ? b.read64(regs[i]):b.read(regs[i]);
    }
    template<class B> static bool idle(B &b){
        if(!b.owned())return false;
        return Routes::check([&](unsigned off){return b.read(off);},Routes::Stage::AfterUsb) &&
               peersKnown(b) && b.read(0x84010)==normal[3] && b.read(0x84030)==normal[4] &&
               !(b.read(cb)&1) && !(b.read(cb+0x58)&0xc00001feu) &&
               !(b.read(cb+0x7f4)&1) && b.owned();
    }
    static bool coldRoot(uint64_t x){
        return x!=~0ULL && (x&4095) && (x&0xfff000000000ULL) && (x>>48);
    }
    template<class B> bool capture(B &b,unsigned n){
        if(!idle(b))return false;
        for(unsigned pass=0;pass<2;++pass){
            for(unsigned i=0;i<9;++i){
                auto x=get(b,i);
                if(i<n && x!=normal[i])return false;
                if(pass && prior[i]!=x)return false;
                prior[i]=x;
            }
            if(!idle(b))return false;
        }
        return true;
    }
public:
    unsigned step=0;
    uint32_t diff=0;
    template<class B> bool prepare(B &b){
        if(used)return false;
        used=true;
        if(!capture(b,0) || !prior[0] || prior[1] || prior[2] || !prior[4] ||
           !coldRoot(prior[5]) || !coldRoot(prior[6]) || prior[5]==prior[6])return false;
        for(unsigned i=0;i<9;++i){
            step=i+1;
            if(!idle(b))return false;
            for(unsigned j=0;j<9;++j)if(get(b,j)!=prior[j])return false;
            if(!b.owned())return false;
            if(i==5 || i==6)b.write64(regs[i],0);
            else b.write(regs[i],i==3?0x38011u:normal[i]);
            if(!b.owned())return false;
            const auto observed=get(b,i);
            if(observed!=normal[i]){
                // Report differing bits only for public format constants.
                if(i>=1 && i<=4)diff=static_cast<uint32_t>(observed)^normal[i];
                return false;
            }
            // A format change can alter the view of later registers.
            // Nothing in that view is ever used as an address.
            if(!capture(b,i+1))return false;
        }
        step=10;
        return true;
    }
    template<class B> bool retired(B &b){
        return step==10 && capture(b,9);
    }
};
}

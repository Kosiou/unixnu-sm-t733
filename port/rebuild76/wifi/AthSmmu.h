#pragma once
#include "AthRoute.h"
#include "AthPeer.h"
#include "DmaTables.h"

namespace t733::ath {
// One exclusive, pre-reserved bank. The backend must own the slot, bank and
// ASID until detach completes. It supplies ordered accesses and barriers.
// No discovery by probing other banks, global invalidation, or fault clears.
class WlanContext {
    using Stage=Routes::Stage;
    static constexpr unsigned bank=Routes::context, slot=Routes::candidate;
    static constexpr unsigned cb=(128+bank)*4096;
    static constexpr uint64_t asid=uint64_t(bank+1)<<48;
    static constexpr unsigned cbar=0x1000+4*bank,cba2r=0x1800+4*bank;
    static constexpr unsigned smr=0x800+4*slot,route=0xc00+4*slot;
    static constexpr unsigned fsr=cb+0x58,status=cb+0x7f4;
    enum Index:unsigned { VA,Kind,High,Low,Root,Upper,Attr0,Attr1,Control,Target,Match,Count };
    static constexpr unsigned offset[Count]={cba2r,cbar,cb+16,cb+48,cb+32,cb+40,cb+56,cb+60,cb,route,smr};
    struct Image { uint64_t value[Count]{}; };
    Image saved{},expected{},native{},configured{};
    bool nativeCaptured=false,configuredCaptured=false;
    bool attempted=false,acquired=false,unusable=false,installed=false,ended=false;
    uint64_t root=0;
    // ID0=0x4c017e4d supports S1 only, with no stage-2 or nested
    // translation. Never write back type 0, even if a disabled bank
    // initially read as zero. The restored value must be supported.
    static bool restorableKind(uint64_t k){return (k&0x30000)==0x10000;}
    Stage stage()const{
        if(expected.value[Match])return Stage::Attached;
        return expected.value[Target]==bank?Stage::Staged:Stage::AfterUsb;
    }
    template<class Bus> static uint64_t get(Bus &bus,unsigned i){
        return i==Root || i==Upper ? bus.read64(offset[i]) : bus.read(offset[i]);
    }
    template<class Bus> static bool stable(Bus &bus,Stage s){
        if(!bus.owned())return false;
        auto read=[&](unsigned off){return bus.read(off);};
        return Routes::check(read,s) && peersKnown(bus) && !(bus.read(status)&1) &&
               !(bus.read(fsr)&0xc00001feu) && bus.owned();
    }
    template<class Bus> bool same(Bus &bus)const{
        if(!stable(bus,stage()))return false;
        for(unsigned i=0;i<Count;++i)if(get(bus,i)!=expected.value[i])return false;
        return bus.owned();
    }
    template<class Bus> bool set(Bus &bus,unsigned i,uint64_t v){
        if(i==Kind && !restorableKind(v))return false;
        if(!bus.owned() || get(bus,i)!=expected.value[i])return false;
        if(v==expected.value[i])return true;
        if(i==Root || i==Upper)bus.write64(offset[i],v);
        else bus.write(offset[i],static_cast<uint32_t>(v));
        if(!bus.owned()){unusable=true;return false;}
        const auto observed=get(bus,i);
        // The live CB4 driver observes ASIDPNE (bit 12) read back as zero.
        // Accept only that specific transition during the initial enable
        // from zero. Pin the observed word for every later health check.
        if(i==Control && expected.value[i]==0 && v==0xc01127 &&
           observed==0xc00127 && !ended && nativeCaptured && stage()==Stage::AfterUsb &&
           get(bus,Control)==observed && bus.owned()){
            expected.value[i]=observed;
            return true;
        }
        if(observed!=v){
            // A dropped write can be unwound after PAS stops. An unknown
            // register value is not ours to replace.
            if(observed!=expected.value[i])unusable=true;
            return false;
        }
        expected.value[i]=observed;
        return true;
    }
    // On SM7325, TCR2/TCR also select which TTBR bits are visible.
    // Snapshot in the actual access format before installing any table.
    template<class Bus> bool captureConfigured(Bus &bus){
        if(!stable(bus,Stage::AfterUsb) || get(bus,Control) || get(bus,Match) ||
           get(bus,Target)!=0x200ff || !bus.owned())return false;
        for(unsigned i=Root;i<Control;++i)expected.value[i]=get(bus,i);
        if(!same(bus))return false;
        configured=expected;
        configuredCaptured=true;
        return true;
    }
    template<class Bus> bool invalidate(Bus &bus){
        if(!same(bus))return false;
        bus.write(cb+0x610,bank+1);
        if(!bus.owned()){unusable=true;return false;}
        bus.write(cb+0x7f0,0xffffffff);
        for(unsigned i=0;i<2000;++i){
            if(!bus.owned())break;
            if(!(bus.read(status)&1))return same(bus);
            bus.delayUs();
        }
        unusable=true;
        return false;
    }
public:
    template<class Bus> bool available(Bus &bus)const{
        if(attempted || !stable(bus,Stage::AfterUsb))return false;
        // The live table cannot establish ownership. Also require a grant,
        // translation disabled, empty roots and an idle, fault-free bank.
        return restorableKind(get(bus,Kind)) && !(get(bus,Control)&1) && !get(bus,Root) && !get(bus,Upper) &&
               stable(bus,Stage::AfterUsb);
    }
    template<class Bus> uint64_t attach(Bus &bus,uint64_t physical){
        if(attempted || physical<0x80000000ULL || physical>=DmaTables::limit ||
           (physical&(DmaTables::page-1)) || !available(bus))return 0;
        attempted=true;
        root=physical;
        for(unsigned i=0;i<Count;++i)saved.value[i]=get(bus,i);
        expected=saved;
        if(!restorableKind(saved.value[Kind]) || (saved.value[Control]&1) || saved.value[Root] || saved.value[Upper] ||
           saved.value[Target]!=0x200ff || saved.value[Match] || !same(bus))return 0;
        acquired=true;
        // 32-bit IOVA, 36-bit PA, 4 KiB granule, outer-shareable WBWA
        // walks, TTBR1 disabled. MAIR index zero is Normal NC. Keep ACTLR
        // untouched. Record faults without interrupting or stalling the bus.
        // Preserve an exact, previously verified active-DPU-compatible
        // TCR2. Do not toggle TBI or write a readback-only bit.
        const bool pinned=saved.value[High]==0x38071 && saved.value[VA]==1 &&
            saved.value[Kind]==0x1f300 && saved.value[Low]==0x80802520 && !saved.value[Control];
        if(pinned && (bus.read(0x84010)!=0x38071 || bus.read(0x84030)!=0x80802520))return 0;
        const Image desired{{1,0x1f300,pinned?0x38071u:0x38011u,0x80802520,asid|root,asid,
                            0x44,0,0xc01127,bank,0x80011c00}};
        if(!set(bus,Control,0))return 0;
        // CBAR and CBA2R can change how the banked fields are read.
        // Never carry a TTBR or attribute across formats. No translator
        // is active, and neither stream is routed to this bank.
        if(!set(bus,VA,desired.value[VA]) || !set(bus,Kind,desired.value[Kind]))return 0;
        for(unsigned i=High;i<Control;++i)expected.value[i]=get(bus,i);
        if(!same(bus))return 0;
        native=expected;
        nativeCaptured=true;
        if(native.value[Root] || native.value[Upper] || (pinned && native.value[High]!=0x38071))return 0;
        for(unsigned i=High;i<Root;++i){
            if(!set(bus,i,desired.value[i])){
                if(!unusable && bus.owned() && !captureConfigured(bus))unusable=true;
                return 0;
            }
        }
        if(!captureConfigured(bus) || configured.value[Root] || configured.value[Upper])return 0;
        for(unsigned i=Root;i<Control;++i)if(!set(bus,i,desired.value[i]))return 0;
        if(!invalidate(bus))return 0;
        // Last write exposes the pair of SIDs. No unprotected DMA window.
        for(unsigned i=Control;i<=Match;++i)
            if(!same(bus) || !set(bus,i,desired.value[i]))return 0;
        if(!same(bus))return 0;
        installed=true;
        return expected.value[Root]&((1ULL<<48)-1);
    }
    // Cheap checks between full table snapshots. The lease must itself
    // prevent reallocation while reads or a change of state are in flight.
    template<class Bus> bool active(Bus &bus)const{
        return installed && !unusable && !ended && bus.owned() &&
               !(bus.read(fsr)&0xc00001feu) && get(bus,Match)==expected.value[Match] &&
               get(bus,Target)==bank && get(bus,Control)==expected.value[Control] &&
               get(bus,Root)==(root|asid) && bus.owned();
    }
    template<class Bus> bool healthy(Bus &bus)const{
        return installed && !ended && !unusable && same(bus);
    }
    template<class Bus> bool detached(Bus &bus,uint64_t physical)const{
        return attempted && acquired && !unusable && ended && root && physical==root &&
               stage()==Stage::AfterUsb && same(bus) && !(get(bus,Control)&1) &&
               !get(bus,Root) && !get(bus,Upper) && same(bus);
    }
    // PAS shutdown and all driver/IRQ completions must already be confirmed.
    template<class Bus> bool detach(Bus &bus,uint64_t physical,bool stopped){
        if(!stopped || !attempted || ended || unusable || !acquired ||
           physical!=root || !same(bus))return false;
        ended=true;
        if(!set(bus,Match,0) || !same(bus) || !set(bus,Target,saved.value[Target]) ||
           !same(bus) || !set(bus,Control,0))return false;
        // Invalidate only our ASID, and only after it has been configured.
        if(configuredCaptured && expected.value[Root]!=configured.value[Root] && !invalidate(bus))return false;
        // Restore TTBRs while ASID width and VA64 still match the installation.
        if(configuredCaptured){
            for(unsigned i=Control;i>Root;--i)if(!set(bus,i-1,configured.value[i-1]))return false;
            if(!same(bus))return false;
        }
        if(nativeCaptured){
            if(!set(bus,Low,native.value[Low]) || !set(bus,High,native.value[High]))return false;
            for(unsigned i=Root;i<Control;++i)expected.value[i]=native.value[i];
            if(!same(bus))return false;
        }
        if(!set(bus,Kind,saved.value[Kind]) || !set(bus,VA,saved.value[VA]))return false;
        for(unsigned i=High;i<Control;++i)expected.value[i]=saved.value[i];
        if(!same(bus))return false;
        return set(bus,Control,saved.value[Control]) && same(bus) && stage()==Stage::AfterUsb;
    }
};
}

// Snapshot only. No stream or context bank is changed or assigned by this code.
#pragma once
namespace t733 {
struct BusSurvey {
    unsigned slots=0,banks=0,pages=0,empty=0,used=0,invalid=0;
    unsigned wlan=0,wide=0,usb=0,ufs=0,dpu=0;
    unsigned slot[2]={255,255},route[2]={~0u,~0u};
    unsigned cfg[2]{},level=0;
    static bool match(unsigned smr,unsigned sid){
        return (smr>>31) && !((smr^sid)&0xffffu&~((smr>>16)&0x7fffu));
    }
    template<class Mmu,class Gpio> bool capture(Mmu mmu,Gpio pin){
        *this=BusSurvey{};
        const auto a=mmu(0x20),b=mmu(0x24),c=mmu(0x28);
        slots=a&255; banks=b&255; pages=1u<<(((b>>28)&7)+1);
        if(!(a&(1u<<30)) || !(c&4096) || (b>>31) || pages>128 ||
           !slots || slots>128 || banks<2 || banks>128 || pages+banks>256)return false;
        bool busy[128]{};
        for(unsigned i=0;i<slots;++i){
            const auto smr=mmu(0x800+i*4);
            if(!(smr>>31)){++empty;continue;}
            const auto r=mmu(0xc00+i*4);
            if(!((r>>16)&3)){
                const unsigned cb=r&255;
                if(cb>=banks)++invalid;
                else if(!busy[cb]){busy[cb]=true;++used;}
            }
            usb+=match(smr,0xe0);ufs+=match(smr,0x80);dpu+=match(smr,0x900);
            for(unsigned j=0;j<2;++j){
                if(!match(smr,0x1c00+j))continue;
                if(slot[j]!=255 || ((smr>>16)&0x7ffe))++wide;
                slot[j]=i;route[j]=r;wlan|=1u<<j;
            }
        }
        for(unsigned i=0;i<2;++i){
            cfg[i]=pin(i*4096);
            level|=(pin(i*4096+4)&1)<<i;
        }
        return true;
    }
    bool same(const BusSurvey &b)const{
        return slots==b.slots && banks==b.banks && pages==b.pages && empty==b.empty &&
               used==b.used && invalid==b.invalid && wlan==b.wlan && wide==b.wide &&
               usb==b.usb && ufs==b.ufs && dpu==b.dpu && slot[0]==b.slot[0] && slot[1]==b.slot[1] &&
               route[0]==b.route[0] && route[1]==b.route[1] &&
               level==b.level && cfg[0]==b.cfg[0] && cfg[1]==b.cfg[1];
    }
};
}

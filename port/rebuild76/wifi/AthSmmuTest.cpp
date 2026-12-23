#include "AthSmmu.h"
#include "WlanCold.h"
#include <cassert>
#include <cstdio>
#include <map>
using namespace t733::ath;
using U=uint64_t;
constexpr U root=0x123456000ULL;
constexpr unsigned cb=0x8a000,smr=0x824,s2cr=0xc24;
struct Bus {
    std::map<unsigned,U> reg;
    unsigned tbi=0;
    bool grant=true,asidPneZero=false,tcrView=false,views=false,occupied=false,badRestore=false;
    unsigned reads=0,writes=0,drop=0,damage=0,lost=0,invalidations=0;
    unsigned ticks=0,delay=2;
    bool owned()const{return grant;}
    Bus(){
        reg[0]=0x2b0406;reg[0x20]=0x4c017e4d;reg[0x24]=0x6000003d;reg[0x28]=0x5111;reg[0x48]=0;
        const unsigned input[]={0x800000c0,0x80000100,0x80000060,0x80000080,0x84020900,
            0x800000a0,0x800000e0,0x801104e4,0x801104e4};
        const unsigned bank[]={0,1,2,3,4,5,9,6,7};
        for(unsigned i=0;i<77;++i){
            reg[0x800+4*i]=i<9?input[i]:0;
            reg[0xc00+4*i]=i<9?bank[i]:0x200ff;
        }
        for(unsigned i=0;i<10;i++)reg[(128+i)*4096]=0;
        reg[0x84000]=0xc01127;
        reg[0x1010]=0x1f300;reg[0x1810]=1;
        reg[0x84020]=(5ULL<<48)|0x90000000;
        reg[0x84028]=5ULL<<48;
        reg[0x1028]=0x10000;reg[0x1828]=0;
        reg[cb]=0x400;reg[cb+16]=0x42;reg[cb+48]=0x60;
        reg[cb+32]=reg[cb+40]=0;
        reg[cb+56]=0xabcd;reg[cb+60]=0xaa55;
        reg[cb+0x58]=0;reg[cb+0x7f4]=0;
    }
    unsigned read(unsigned off){
        assert(grant && off!=cb+32 && off!=cb+40);
        ++reads;
        return unsigned(reg.at(off));
    }
    U read64(unsigned off){
        assert(grant && (off==cb+32 || off==cb+40 || off==0x84020 || off==0x84028));
        ++reads;
        return reg.at(off);
    }
    void invariant(){
        if(reg.at(smr)){
            assert(reg.at(smr)==0x80011c00 && reg.at(s2cr)==10);
            assert(reg.at(cb)==(asidPneZero?0xc00127u:0xc01127u) && reg.at(cb+32)==(root|(11ULL<<48)));
            assert(reg.at(cb+40)==(11ULL<<48) && reg.at(cb+48)==0x80802520);
            assert(reg.at(cb+16)==(0x38011|tbi) && reg.at(cb+56)==0x44 && !reg.at(cb+60));
            assert(reg.at(0x1028)==0x1f300 && reg.at(0x1828)==1 && invalidations>0);
        }
    }
    void store(unsigned off,U val){
        assert(grant);
        ++writes;
        if(writes==drop)return;
        if(off==0x1028)assert((val&0x30000)==0x10000);
        if(views && off==0x1028){
            if(val==0x1f300){
                reg.at(cb+16)=0x35;reg.at(cb+56)=0x37;
                if(occupied)reg.at(cb+32)=0x1000;
            }else{
                assert(reg.at(cb+16)==0x35 && reg.at(cb+56)==0x37);
                assert(reg.at(cb+32)==(occupied?0x1000u:0u));
                reg.at(cb+16)=0x42;reg.at(cb+56)=badRestore?0:0xabcd;
                reg.at(cb+32)=0;
            }
        }
        if(tcrView && off==cb+48){
            if(val==0x80802520){
                reg.at(cb+32)=0x7000000000000ULL;
                reg.at(cb+56)=0x16;
            }else{
                assert(reg.at(cb+32)==0x7000000000000ULL && reg.at(cb+56)==0x16);
                reg.at(cb+32)=0;
                reg.at(cb+56)=0xabcd;
            }
        }
        if(tbi && off==cb+16){assert(val==0x38011);val|=tbi;}
        if(asidPneZero && off==cb)val&=~0x1000ULL;
        reg.at(off)=val;
        invariant();
        if(writes==damage)reg.at(off)^=0x80;
        if(writes==lost)grant=false;
    }
    void write(unsigned off,unsigned value){
        assert(grant);
        if(off==cb+0x610){
            assert(value==11 && !reg.at(smr) && !(reg.at(cb)&1));
            ++invalidations;return;
        }
        if(off==cb+0x7f0){
            assert(value==~0u && !reg.at(cb+0x7f4));
            ticks=0;reg.at(cb+0x7f4)=1;return;
        }
        assert(off==smr || off==s2cr || off==0x1028 || off==0x1828 ||
               off==cb || off==cb+16 || off==cb+48 || off==cb+56 || off==cb+60);
        store(off,value);
    }
    void write64(unsigned off,U val){
        assert(off==cb+32 || off==cb+40);
        store(off,val);
    }
    void delayUs(){if(++ticks==delay)reg.at(cb+0x7f4)=0;}
};
#include "ColdCases.inc"
int main(){
    coldTests();
    Bus b;
    const auto before=b.reg;
    WlanContext c;
    assert(c.available(b) && !b.writes && !c.healthy(b));
    assert(c.attach(b,root)==root && c.healthy(b));
    const auto active=b.writes;
    assert(!c.attach(b,root) && !c.detach(b,root,false) && !c.detach(b,root+4096,true));
    assert(b.writes==active && c.healthy(b));
    assert(c.detach(b,root,true) && !c.healthy(b) && b.reg==before);
    assert(!c.detach(b,root,true) && !c.attach(b,root) && b.invalidations==2);
    for(U p:{0ULL,0x1000ULL,0x80000001ULL,1ULL<<36}){
        Bus x;WlanContext d;assert(!d.attach(x,p) && !x.writes);
    }
    for(unsigned off:{0u,0x20u,0x24u,0x28u,0x48u,smr,s2cr,cb,cb+32,cb+40,cb+0x58,cb+0x7f4}){
        Bus x;WlanContext d;
        x.reg.at(off)^=off==cb+0x58?2:1;
        assert(!d.attach(x,root) && !x.writes);
    }
    for(unsigned i=0;i<77;++i){
        Bus x;WlanContext d;
        x.reg.at(0xc00+i*4)=10;
        assert(!d.attach(x,root) && !x.writes);
    }
    for(unsigned i=0;i<10;i++){
        Bus x;WlanContext d;x.reg[(128+i)*4096]^=1;
        assert(!d.attach(x,root) && !x.writes);
    }
    for(unsigned off:{0x1010u,0x1810u,0x84020u,0x84028u}){
        Bus x;WlanContext d;x.reg[off]^=off>=0x84020?(14ULL<<48):1;
        assert(!d.attach(x,root) && !x.writes);
    }
    {Bus x;WlanContext d;assert(d.attach(x,root));
     x.reg[0x84020]=(11ULL<<48)|0x90000000;
     assert(!d.healthy(x) && !d.detach(x,root,true) && x.writes==active);}
    {Bus x;WlanContext d;x.asidPneZero=true;
     assert(d.attach(x,root)==root && d.active(x) && d.healthy(x));
     assert(d.detach(x,root,true) && x.reg==before);}
    {Bus x;WlanContext d;x.asidPneZero=true;
     assert(d.attach(x,root)==root);x.reg[cb]^=0x1000;
     assert(!d.healthy(x) && !d.active(x) && !d.detach(x,root,true));}
    for(unsigned type:{0u,2u,3u}){
        Bus x;WlanContext d;x.reg[0x1028]=type<<16;
        assert(!d.available(x) && !d.attach(x,root) && !x.writes);
    }
    for(unsigned step=1;step<=b.writes;++step){
        Bus x;WlanContext d;
        x.drop=step;
        if(step<=active){
            assert(!d.attach(x,root) && !d.healthy(x));
            assert(d.detach(x,root,true) && x.reg==before);
        }else{
            assert(d.attach(x,root)==root);
            assert(!d.detach(x,root,true) && !d.healthy(x));
        }
        Bus y;WlanContext e;
        y.damage=step;
        if(step<=active)assert(!e.attach(y,root));
        else assert(e.attach(y,root)==root);
        assert(!e.detach(y,root,true) && y.writes==step);
    }
    for(unsigned i=1;i<=b.writes;++i){
        Bus x;WlanContext d;x.lost=i;
        if(i<=active)assert(!d.attach(x,root));
        else assert(d.attach(x,root)==root);
        assert(!d.detach(x,root,true) && x.writes==i && !d.active(x));
    }
    {Bus x;WlanContext d;assert(d.attach(x,root) && d.active(x));x.grant=false;
     assert(!d.active(x) && !d.healthy(x) && !d.detach(x,root,true) && x.writes==active);}
    {Bus x;WlanContext d;x.grant=false;assert(!d.attach(x,root) && !x.reads && !x.writes);}
    {Bus x;WlanContext d;x.delay=2001;assert(!d.attach(x,root) && !x.reg[smr] && !d.detach(x,root,true));}
    {Bus x;WlanContext d;assert(d.attach(x,root));x.delay=2001;
     assert(!d.detach(x,root,true) && !x.reg[smr] && !(x.reg[cb]&1));}
    {Bus x;WlanContext d;assert(d.attach(x,root));x.reg[0xc18]=8;
     assert(!d.healthy(x) && !d.detach(x,root,true) && x.writes==active);}
    {Bus x;WlanContext d;assert(d.attach(x,root));x.reg[cb+0x58]=2;
     assert(!d.healthy(x) && !d.detach(x,root,true) && x.writes==active);}
    {Bus x;WlanContext d;x.tcrView=true;
     assert(!d.attach(x,root) && !x.invalidations && !x.reg.at(smr));
     assert(d.detach(x,root,true) && x.reg==before && !x.invalidations);}
    for(bool occupied:{false,true}){
        Bus x;WlanContext d;x.views=true;x.occupied=occupied;
        assert(d.attach(x,root)==(occupied?0:root));
        assert(d.detach(x,root,true) && x.reg==before);
        assert(x.invalidations==(occupied?0u:2u));
    }
    {Bus x;WlanContext d;x.views=true;x.badRestore=true;
     assert(d.attach(x,root)==root && !d.detach(x,root,true) && !x.reg[cb]);}
    printf("PASS simulated T733 SMMU attach/detach, 77 bank conflicts, %u dropped/corrupt operations\n",2*b.writes);
}

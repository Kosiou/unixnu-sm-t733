#pragma once
#include "RailCycle.h"
#include <cassert>
namespace {
using namespace t733;
using namespace t733::equal;
const Resources db={{0x30000,6},{0x30010,8},{0x300b0,3}};
struct Mock {
    uint32_t r[0x10000/4]={};
    unsigned ticks=0, sent=0, writes=0, skip=0, signals=0, ackCount=0;
    unsigned delay[3]={2,3,4};
    unsigned held=0, incomplete=0, stale=0, corrupt=0, newOwner=0;
    unsigned startWrites[3]={};
    bool elevated=false, active=false, logIdle=true;
    uint32_t &reg(unsigned o) {assert(o%4==0 && o<sizeof(r));return r[o/4];}
    Mock() {
        reg(12)=0x800c8104;reg(gpu)=1;
        reg(gpu+16)=255;reg(gpu+20)=trigger;reg(gpu+24)=reg(status)=1;
        for(unsigned i=0;i<8;++i) reg(gpu+0x3c+20*i)=0x10101;
        for(unsigned i=0;i<3;++i) {
            unsigned a=gpu+0x34+20*gpuIndex[i];
            reg(a)=address[i];reg(a+4)=value[i];
        }
    }
    bool ready() {return !corrupt || sent<corrupt;}
    uint32_t read(unsigned off){return reg(off);}
    void write(unsigned off,uint32_t x) {
        assert(!active);
        bool allowed=off==t733::equal::ctrl || off==enable || off==wait || (off==ack && x==2 && (reg(irq)&2));
        for(unsigned i=0;i<9;++i) for(unsigned j=0;j<3;++j) allowed|=off==field(i,j);
        assert(allowed);
        if(++writes==skip) return;
        if(off==ack){reg(irq)&=~x;++ackCount;return;}
        if(off==t733::equal::ctrl && !x) assert(reg(t733::equal::ctrl)!=trigger);
        if(off==t733::equal::ctrl && x==trigger) {
            assert(sent<3 && reg(t733::equal::ctrl)==mode && reg(status)==1);
            unsigned first=6-3*sent;
            assert(reg(enable)==(7u<<first) && reg(wait)==reg(enable));
            for(unsigned i=0;i<3;++i) {
                assert(!reg(field(first+i,3)));
                assert(reg(field(first+i,0))==0x10108);
                assert(reg(field(first+i,1))==address[i]);
                const unsigned target[]={8,6,3};
                assert(reg(field(first+i,2))==(sent==1?target[i]:value[i]));
            }
            // Prior completion bits persist throughout subsequent transactions.
            if(sent) assert(reg(field(first+3,3))==0x10101);
            startWrites[sent++]=writes;
            active=true;ticks=0;
            reg(status)=logIdle?1:0;
        }
        reg(off)=x;
    }
    void pause() {
        if(!active || ++ticks!=delay[sent-1]) return;
        if(signals&(1u<<(sent-1))) reg(irq)=2;
        const unsigned first=9-3*sent;
        for(unsigned i=0;i<3;++i) reg(field(first+i,3))=0x10101;
        if(sent==incomplete) reg(field(first+1,3))=0x101;
        if(sent==stale) reg(field(0,3))=0x10101;
        if(sent==newOwner) reg(enable)=0x1000;
        reg(status)=sent==held?0:1;
        if(sent==held || sent==incomplete) return;
        active=false;elevated=sent==2;
    }
};
}

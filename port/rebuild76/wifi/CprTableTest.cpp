#include "CprTable.h"
#include <cassert>
using namespace t733;
int main(){
    CprTable t;
    unsigned mem[CprTable::span/4]{};
    unsigned calls=0,inject=0;
    auto read=[&](unsigned off){
        assert(off<sizeof(mem) && !(off&3));
        return mem[off/4]^unsigned(++calls==inject);
    };
    auto run=[&](){calls=0;return t.inspect(read,sizeof(mem),0x40100);};
    assert(!t.inspect(read,sizeof(mem)-4,0x40100) && !t.inspect(read,sizeof(mem),0x40200) && !calls);
    assert(!run() && t.stable && !t.hits && calls==80);
    for(unsigned i=0;i<40;++i){
        const unsigned k=(i/5*0xc8+i%5*16)/4;
        mem[k]=0x40100;
        assert(!run() && !t.peak);
        mem[k+1]=950;
        assert(run() && calls==82 && t.peak==950 && t.offset==4*k+4 && t.ties==1);
        for(inject=42;inject<=82;++inject)assert(!run() && !t.stable);
        inject=0;
        mem[k]=mem[k+1]=0;
    }
    mem[0]=mem[4]=0x40100;mem[1]=mem[5]=950;
    assert(!run() && t.hits==2 && t.ties==2);
    mem[1]=900;
    assert(run() && t.peak==950 && t.offset==20 && t.ties==1);
}

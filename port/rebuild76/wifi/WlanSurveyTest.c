// Host only. Exercise the exact one-shot observer with bounded register access.
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
static struct {unsigned smmu,smmu_size,stream,protected_stream,protected_bank;}
    board={0x15000000,0x100000,0xe0,0x80,3};
static struct {unsigned smmu;bool dtr,configured,failed,reconnect;} u={1,true,true,false,false};
static bool panicking,ready=true,return_pending;
static uint32_t reg[0x100000/4],rootReads;
static uint64_t roots[6];
static unsigned unstable;
static int cable;
static int t733_cable_inputs(void){return cable;}
static uint32_t read_reg(unsigned base,unsigned off){
    assert(base==1 && !(off&3));
    unsigned relative=off&4095;
    assert(off==0 || off==0x20 || off==0x24 || off==0x28 || off==0x48 ||
           (off>=0x800 && off<=0x930) || (off>=0xc00 && off<=0xd30) ||
           (off>=0x1028 && off<=0x1030) || (off>=0x1828 && off<=0x1830) ||
           (off>=0x8a000 && off<0x8d000 && (!relative || relative==0x58 || relative==0x7f4)));
    return reg[off/4];
}
#define T733_SURVEY_HOST
static uint64_t t733_root_read(unsigned off){
    assert(off>=0x8a000 && off<0x8d000 && ((off&4095)==32 || (off&4095)==40));
    unsigned k=2*((off-0x8a000)/4096)+((off&4095)-32)/8;
    ++rootReads;
    return roots[k]^(unstable==rootReads);
}
#include "UsbWlanSurvey.h"
static int first(void){
    struct t733_survey o={0};
    bool pending=true;
    int rc=t733_survey_check(&pending,&o,1);
    assert(pending==(rc<0));
    return rc;
}
int main(void){
    reg[0]=0x290406;reg[8]=0x4c017e4d;reg[9]=0x6000003d;reg[10]=0x5111;
    const unsigned input[]={0x800000c0,0x80000100,0x80000060,0x80000080,0x84020900,
                            0x800000a0,0x800000e0,0x801104e4,0x801104e4};
    const unsigned banks[]={0,1,2,3,4,5,9,6,7};
    for(unsigned i=0;i<77;++i){
        reg[512+i]=i<9?input[i]:0;
        reg[768+i]=i<9?banks[i]:0x200ff;
    }
    for(unsigned i=0;i<77;++i){
        reg[768+i]^=1;
        assert(first()==(int)(100+i) && !rootReads);
        reg[768+i]^=1;
    }
    for(unsigned i=0;i<3;i++){
        unsigned cb=(138+i)*1024;
        reg[cb]=1;assert(first()==4);reg[cb]=0;
        reg[cb+0x7f4/4]=1;assert(first()==5);reg[cb+0x7f4/4]=0;
        reg[cb+0x58/4]=2;assert(first()==6);reg[cb+0x58/4]=0;
    }
    for(unstable=1;unstable<=12;unstable++){rootReads=0;assert(first()==7);}
    unstable=0;
    for(unsigned scenario=0;scenario<729;scenario++){
        unsigned n=scenario,classes=0;
        for(unsigned j=0;j<6;j++,n/=3){
            roots[j]=n%3==2?0x1000:n%3==1?1ULL<<48:0;
            classes|=(n%3)<<(2*j);
        }
        for(unsigned i=0;i<3;i++)reg[0x1828/4+i]=(scenario>>i)&1;
        bool pending=true;
        struct t733_survey o={0};
        assert(t733_survey_check(&pending,&o,1)==-1);
        assert(t733_survey_check(&pending,&o,99999999)==-1 && o.samples==1);
        assert(t733_survey_check(&pending,&o,100000001)==-1);
        assert(t733_survey_check(&pending,&o,200000001)==0);
        assert(!pending && o.classes==classes && o.va64==(scenario&7) && o.samples==3);
        assert(t733_survey_check(&pending,&o,300000001)==-1);
    }
    for(int change=0;change<4;change++){
        bool pending=true;
        struct t733_survey o={0};
        assert(t733_survey_check(&pending,&o,1)==-1);
        if(change==0)roots[0]^=1;
        if(change==1)reg[0x1028/4]^=1;
        if(change==2)reg[0x1828/4]^=1;
        if(change==3)cable=1;
        assert(t733_survey_check(&pending,&o,100000001)==(change==3?10:7) && !pending);
    }
    puts("PASS WPSS24 observer, 729 root layouts, 77 route conflicts, faults, transient values and changes");
}

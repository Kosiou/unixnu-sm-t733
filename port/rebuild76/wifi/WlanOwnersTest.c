// Host only. Exercise the exact one-shot observer with bounded register access.
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
static struct {unsigned smmu,smmu_size,stream,protected_stream,protected_bank;}
    board={0x15000000,0x100000,0xe0,0x80,3};
static struct {uintptr_t smmu;bool dtr,configured,failed,reconnect;} u={1,true,true,false,false};
static bool panicking,ready=true,return_pending;
static uint32_t reg[0x100000/4],rootReads;
static uint64_t roots[6];
static unsigned unstable;
static int cable;
static int t733_cable_inputs(void){return cable;}
static uint32_t read_reg(unsigned base,unsigned off){
    assert(base==1 && !(off&3));
    unsigned relative=off&4095;
    assert(off==0 || off==32 || off==36 || off==40 || off==72 ||
           (off>=0x800 && off<=0x930) || (off>=0xc00 && off<=0xd30) ||
           off==0x1010 || off==0x1810 ||
           (off>=0x1028 && off<=0x1030) || (off>=0x1828 && off<=0x1830) ||
           (off>=0x80000 && off<0x8a000 && !relative) ||
           (off>=0x8a000 && off<0x8d000 && (!relative || relative==16 || relative==48 || relative==56 || relative==60 || relative==0x58 || relative==0x7f4)));
    return reg[off/4];
}
#define T733_SURVEY_HOST
static uint64_t display[2];
static uint64_t t733_root_read(unsigned off){
    assert((off&4095)==32 || (off&4095)==40);
    unsigned j=((off&4095)-32)/8;
    ++rootReads;
    if(off==0x84020 || off==0x84028)return display[j]^(unstable==rootReads);
    assert(off>=0x8a000 && off<0x8d000);
    return roots[2*((off-0x8a000)/4096)+j]^(unstable==rootReads);
}
#include "UsbWlanOwners.h"
static int begin_audit(void){
    bool pending=true;
    struct t733_owners test={0};
    int status=t733_owners_check(&pending,&test,1);
    assert(pending==(status<0));
    return status;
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
        assert(begin_audit()==(int)(100+i) && !rootReads);
        reg[768+i]^=1;
    }
    reg[0x1010/4]=0x1f300;reg[0x1810/4]=1;
    display[0]=(5ULL<<48)|0x12340000;display[1]=5ULL<<48;
    for(unsigned i=0;i<1024;i++){
        for(unsigned k=0;k<10;k++)
            reg[(128+k)*1024]=(i>>k)&1?(k==4?0xc01127:1):0;
        struct t733_owners o={0};
        for(unsigned k=0;k<6;k++)roots[k]=k==0?0x400000ULL:0x1000000001ULL;
        bool pending=true;
        assert(t733_owners_check(&pending,&o,1)==-1);
        assert(t733_owners_check(&pending,&o,10)==-1 && o.scan.samples==1);
        assert(t733_owners_check(&pending,&o,100000001)==-1);
        assert(!t733_owners_check(&pending,&o,200000001) && !pending);
        assert(o.enabled==i && o.display==((i>>4)&1));
        assert(o.layout==(1u<<18) && o.shape==0x555552);
    }
    assert(t733_root_shape(0)==0 && t733_root_shape(~(uint64_t)0)==1);
    for(unsigned i=0;i<8;i++)
        assert(t733_root_shape(4096ULL|((i&4)?1ULL<<48:0)|((i&2)?1ULL<<36:0)|(i&1))==2+i);
    for(unstable=1;unstable<=16;unstable++){
        rootReads=0;assert(begin_audit()==(unstable<13?7:13));
    }
    unstable=0;
    for(int i=-3;i<=4;i++){cable=i;assert(begin_audit()==((i<0||i>3)?9:-1));}
    cable=0;
    for(unsigned k=0;k<14;k++){
        bool pending=true;
        struct t733_owners o={0};
        assert(t733_owners_check(&pending,&o,1)==-1);
        if(k<10)reg[(128+k)*1024]^=1;
        else if(k<13)reg[(128+k)*1024+12]^=1;
        else display[1]^=1ULL<<48;
        assert(t733_owners_check(&pending,&o,100000001)==(k<10?12:k<13?15:13) && !pending);
        if(k<10)reg[(128+k)*1024]^=1;
        else if(k<13)reg[(128+k)*1024+12]^=1;
        else display[1]^=1ULL<<48;
    }
    puts("PASS WPSS25 1024 active masks, DPU ASID, register classes and stability");
    return 0;
}

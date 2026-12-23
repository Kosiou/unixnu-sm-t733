#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
static struct {
    unsigned smmu,smmu_size,stream,protected_stream,protected_bank;
} board={0x15000000,0x100000,0xe0,0x80,3};
static struct {
    unsigned smmu;
    bool dtr,configured,failed,reconnect;
} u={1,true,true,false,false};
static bool panicking,ready=true,return_pending;
static unsigned reads,corrupt;
static uint32_t reg[1024];
static uint32_t read_reg(unsigned base,unsigned off){
    assert(base==1 && !(off&3));
    assert(off==0 || off==0x20 || off==0x24 || off==0x28 || off==0x48 ||
           (off>=0x800 && off<=0x930) || (off>=0xc00 && off<=0xd30));
    return reg[off/4]^(++reads==corrupt);
}
#include "UsbRouteAudit.h"
static int once(void){
    bool pending=true;
    reads=0;
    int rc=t733_audit_once(&pending);
    unsigned count=reads;
    assert(!pending && rc>=0 && t733_audit_once(&pending)==-1 && reads==count);
    return rc;
}
int main(void){
    bool *block[]={&u.dtr,&u.configured,&u.failed,&u.reconnect,&panicking,&ready,&return_pending};
    for(unsigned i=0;i<7;++i){
        bool pending=true;
        *block[i]=!*block[i];
        assert(t733_audit_once(&pending)==-1 && pending && !reads);
        *block[i]=!*block[i];
    }
    unsigned *invalid[]={&u.smmu,&board.smmu,&board.smmu_size,&board.stream,&board.protected_stream,&board.protected_bank};
    for(unsigned i=0;i<6;++i){
        *invalid[i]^=1;
        assert(once()==1 && !reads);
        *invalid[i]^=1;
    }
    reg[0]=0x210406;reg[8]=0x4c017e4d;reg[9]=0x6000003d;reg[10]=0x5111;
    const unsigned input[]={0x800000c0,0x80000100,0x80000060,0x80000080,0x84020900,
                            0x800000a0,0x800000e0,0x801104e4,0x801104e4};
    const unsigned banks[]={0,1,2,3,4,5,8,6,7};
    for(unsigned i=0;i<77;++i){
        reg[512+i]=i<9?input[i]:0;
        reg[768+i]=i<9?banks[i]:0x200ff;
    }
    assert(once()==106);
    reg[768+6]=9;
    assert(once()==0 && reads==320);
    for(corrupt=1;corrupt<=320;++corrupt)assert(once()>0);
    corrupt=0;
    for(unsigned i=0;i<77;++i){
        reg[768+i]^=1;
        assert(once()==(int)(100+i));
        reg[768+i]^=1;
    }
    puts("PASS one-shot USB observer, 7 deferrals, 6 board mismatches, 77 route conflicts, 320 read faults");
}

#define main t733_test_early
#include "WlanOwnersTest.c"
#undef main
#define T733_LATE_HOST
static bool wlan_stream_ready,allow_publish;
static unsigned claims;
static bool wlan_publish(volatile uint8_t *mapping,unsigned pa,unsigned size,
                         unsigned slot,unsigned bank,unsigned stream,unsigned storage){
    assert((uintptr_t)mapping==1 && pa==board.smmu && size==0x100000);
    assert(slot==6 && bank==9 && stream==0xe0 && storage==3);
    ++claims;
    return allow_publish;
}
#include "UsbWlanLate.h"
#ifdef T733_FORMAT_TEST
static int t733_test_late(void){
#else
int main(void){
#endif
    t733_test_early();
    wlan_stream_ready=true;
    for(int v=0;v<10;v++){
        claims=0;
        allow_publish=v!=6;
        for(int i=0;i<10;i++)reg[(128+i)*1024]=0;
        bool pending=true;
        struct t733_late l={0};
        wlan_stream_ready=v!=1;
        int rc=t733_late_check(&pending,&l,1);
        if(v==1){assert(rc==17 && !pending && !claims);continue;}
        assert(rc<0 && pending && !l.owners.scan.samples);
        if(v==2){
            assert(t733_late_check(&pending,&l,180000000002ULL)==16 && !pending && !claims);
            continue;
        }
        reg[0x84000/4]=0xc00127;
        if(v==3)reg[0x89000/4]=1;
        if(v==4)display[0]^=1ULL<<48;
        if(v==5)reg[0xc00/4]^=1;
        rc=t733_late_check(&pending,&l,100000001);
        if(v==5){
            assert(rc==100 && !pending && !claims);
            reg[0xc00/4]^=1;continue;
        }
        assert(rc<0 && pending && l.owners.scan.samples==1 && !claims);
        if(v==7)reg[0x84000/4]=0;
        if(v==8)u.reconnect=true;
        if(v==9)return_pending=true;
        rc=t733_late_check(&pending,&l,200000001);
        if(v==7){assert(rc==18 && !pending && !claims);continue;}
        assert(rc==-1 && pending && !claims);
        if(v>=8){
            assert(l.owners.scan.samples==1);
            u.reconnect=false;return_pending=false;continue;
        }
        rc=t733_late_check(&pending,&l,300000001);
        if(v==4)display[0]^=1ULL<<48;
        assert(!pending && rc==(v==3 || v==4?19:v==6?20:0));
        assert(claims==(unsigned)(v==0 || v==6));
        assert(t733_late_check(&pending,&l,400000001)==-1);
        assert(claims==(unsigned)(v==0 || v==6));
    }
    puts("PASS late DPU wait, one grant, timeout, peer conflicts, unstable controller and shutdown");
    return 0;
}

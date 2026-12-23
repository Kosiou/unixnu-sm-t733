#define T733_FORMAT_TEST
#include "WlanLateTest.c"
#include "WlanReservation.h"
static bool return_used,shutdown_now,lease;
static bool get_system_inshutdown(void){return shutdown_now;}
static bool owned(void){return lease;}
static bool issued;
bool t733_wlan_take_window(struct t733_wlan_window *w){
    assert(claims==1 && !issued);
    issued=true;
    w->mapping=(volatile uint8_t *)u.smmu;
    w->owned=owned;
    return true;
}
static unsigned writes,drop,loss,damage,conflict,replicate;
static void write_reg(uintptr_t base,unsigned off,unsigned value){
    assert(lease && !reg[0x824/4] && !(reg[0x8a000/4]&1) && base==1);
    assert((off==0x1828 && (value==0 || value==1) && !reg[0x1028/4]) ||
           (off==0x1028 && (!value || value==0x1f300) && reg[0x1828/4]==1));
    assert((value==0)!=(reg[off/4]==0));
    ++writes;
    if(writes==drop)return;
    if(replicate==1 && off==0x1028 && !value)return;
    if(replicate==2 && off==0x1828 && !value)return;
    reg[off/4]=value;
    if(writes==damage)reg[off/4]^=0x20;
    if(writes==loss)lease=false;
    if(writes==conflict)reg[0x824/4]=0x80011c00;
    if(replicate==3 && off==0x1828 && !value)reg[0x8a010/4]^=2;
    if(!replicate && off==0x1028){roots[0]=value?0:0xabcd123456781234ULL;roots[1]=value?0:0x123456789abcdef0ULL;}
}
#include "UsbWlanFormat.h"
#include "FormatReview.h"
static struct t733_review_sample snapshot(void){
    return (struct t733_review_sample){
        reg[0x1028/4],reg[0x1828/4],
        {reg[0x8a000/4],reg[0x8a010/4],reg[0x8a030/4],reg[0x8a038/4],
         reg[0x8a03c/4],roots[0],roots[1]},true};
}
static int trial(unsigned mode,unsigned n){
    writes=claims=0;
    drop=mode==1?n:0;damage=mode==2?n:0;loss=mode==3?n:0;conflict=mode==4?n:0;
    lease=allow_publish=true;issued=false;shutdown_now=mode==5;
    reg[0x824/4]=reg[0x1028/4]=reg[0x1828/4]=0;
    for(unsigned i=0;i<3;i++){
        reg[(138+i)*1024]=0x400;
        reg[(138+i)*1024+12]=1;
        roots[i*2]=0xabcd123456781234ULL+i;
        roots[i*2+1]=0x123456789abcdef0ULL+i;
    }
    if(mode==6)roots[n]=0;
    if(mode==7)reg[0x1028/4]=4;
    cable=mode==8?1:0;
    bool pending=true;
    struct t733_format f={0};
    assert(t733_format_check(&pending,&f,1)<0);
    assert(t733_format_check(&pending,&f,100000001)<0);
    struct t733_review_sample before=snapshot();
    int rc=t733_format_check(&pending,&f,200000001);
    struct t733_review_sample after=snapshot();
    assert(!pending && t733_format_check(&pending,&f,300000001)<0);
    if(replicate){
        unsigned changes=t733_changes(&before,&after);
        assert(changes==(replicate==1?(T733_DIFF_KIND|T733_DIFF_WIDTH):replicate==2?T733_DIFF_WIDTH:T733_DIFF_TCR2));
        after.stable=false;
        assert(t733_changes(&before,&after)==T733_DIFF_UNVERIFIED);
        assert(rc==35 && !f.restored && f.view==153 && f.late.owners.scan.samples==3);
        assert((reg[0x1028/4]!=0)==(replicate==1));
        assert((reg[0x1828/4]!=0)==(replicate!=3));
    }
    if(!rc)assert(f.restored && !f.view && writes==4);
    if(f.restored)assert(!reg[0x1028/4] && !reg[0x1828/4] && roots[0]==0xabcd123456781234ULL);
    if(mode>1 && mode<5)assert(writes==n);
    if(mode>=5)assert(!writes);
    return rc;
}
int main(void){
    t733_test_late();
    for(unsigned i=0;i<512;i++){
        struct t733_review_sample a={.stable=true},b={
            i&1,i&2,{i&4,i&8,i&16,i&32,i&64,(uint64_t)(i&128)<<42,(uint64_t)(i&256)<<42},true};
        assert(t733_changes(&a,&b)==i);
        assert(t733_changes(NULL,&b)==T733_DIFF_UNVERIFIED);
    }
    puts("PASS offline comparison, 512 change masks, missing and unstable snapshots");
    assert(!trial(0,0));
    for(unsigned mode=1;mode<=4;mode++)for(unsigned i=1;i<=4;i++)assert(trial(mode,i));
    for(unsigned i=0;i<6;i++)assert(trial(6,i));
    assert(trial(5,0) && trial(7,0) && trial(8,0));
    for(replicate=1;replicate<=3;replicate++)assert(trial(0,0)==35);
    puts("PASS three independent simulations produce format=35 samples=3 view=153 restored=0");
    puts("PASS private format round trip, 16 dropped/corrupt writes, ownership and routing changes, shutdown and wrong state");
}

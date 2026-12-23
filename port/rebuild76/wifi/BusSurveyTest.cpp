#include <initializer_list>
#include "BusSurvey.h"
#include <cassert>
int main(){
    unsigned mm[1024]{};
    mm[8]=0x40000040;mm[9]=0x60000030;mm[10]=4096;
    auto map=[&](unsigned i,unsigned smr,unsigned bank){mm[512+i]=0x80000000|smr;mm[768+i]=bank;};
    map(0,0x80,3);map(1,0xe0,9);map(4,0x4020900,4);
    auto read=[&](unsigned n){
        assert(n==32 || n==36 || n==40 || (n>=0x800 && n<0x900) || (n>=0xc00 && n<0xd00));
        return mm[n/4];
    };
    auto gpio=[](unsigned n){assert(n==0||n==4||n==4096||n==4100);return unsigned(n==4);};
    t733::BusSurvey a,b;
    assert(a.capture(read,gpio) && a.ufs==1 && a.dpu==1 && a.usb==1 && !a.wlan && a.empty==61 && a.level==1);
    assert(b.capture(read,gpio) && a.same(b));
    map(2,0x11c00,11);
    assert(b.capture(read,gpio) && !a.same(b) && b.wlan==3 && !b.wide && b.used==4 && b.slot[1]==2);
    map(3,0x1c00,11);
    assert(b.capture(read,gpio) && b.wide==1 && b.used==4);
    map(2,0x1c01,80);
    assert(b.capture(read,gpio) && !b.wide && b.wlan==3 && b.invalid==1);
    map(2,0x31c00,0x10000);
    assert(b.capture(read,gpio) && b.wide && !b.invalid);
    for(auto n:{8,9,10}){
        unsigned prev=mm[n];mm[n]=0;
        assert(!a.capture(read,gpio));mm[n]=prev;
    }
}

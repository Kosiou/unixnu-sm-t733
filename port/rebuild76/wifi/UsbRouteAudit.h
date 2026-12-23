// Include in the opt-in USB translation unit only. No address from the host,
// no new mapping, no context-bank accesses and no radio startup.
#pragma once
#include "RouteLayout.h"
static unsigned t733_usb_routes(void){
    if(!u.smmu || board.smmu!=0x15000000 || board.smmu_size!=0x100000 ||
       board.stream!=0xe0 || board.protected_stream!=0x80 || board.protected_bank!=3)return 1;
    uint32_t prior=0;
    for(unsigned pass=0;pass<2;++pass){
        uint32_t control=read_reg(u.smmu,0);
        if((control&0x409)!=0x400 || (pass && prior!=control) ||
           read_reg(u.smmu,0x20)!=0x4c017e4d || read_reg(u.smmu,0x24)!=0x6000003d ||
           read_reg(u.smmu,0x28)!=0x5111 || read_reg(u.smmu,0x48))return 2;
        prior=control;
        for(unsigned i=0;i<T733_ROUTE_COUNT;++i){
            uint32_t smr=read_reg(u.smmu,0x800+4*i);
            uint32_t route=read_reg(u.smmu,0xc00+4*i);
            if(!t733_base_route(i,smr,route,true))return 100+i;
        }
    }
    if(read_reg(u.smmu,0)!=prior || read_reg(u.smmu,0x48))return 3;
    return 0;
}
// Called only by the USB worker with controller_owner held, after polling.
// Return the report to the caller so logging happens outside that lock.
static int t733_audit_once(bool *pending){
    if(!*pending || panicking || !ready || !u.dtr || !u.configured ||
       u.failed || u.reconnect || return_pending)return -1;
    *pending=false;
    return (int)t733_usb_routes();
}

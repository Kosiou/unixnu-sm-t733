#pragma once
#include <stdint.h>
#include <stdbool.h>
// Shared by the USB read-only observer and the separate WLAN state machine.
enum { T733_ROUTE_COUNT=77, T733_WLAN_SLOT=9, T733_WLAN_BANK=10 };
static inline bool t733_base_route(unsigned i,uint32_t smr,uint32_t route,bool after_usb){
    static const uint32_t valid[9]={
        0x800000c0,0x80000100,0x80000060,0x80000080,0x84020900,
        0x800000a0,0x800000e0,0x801104e4,0x801104e4
    };
    static const uint32_t original[9]={0,1,2,3,4,5,8,6,7};
    if(i>=T733_ROUTE_COUNT)return false;
    if(i>=9)return !smr && route==0x200ff;
    return smr==valid[i] && route==((i==6 && after_usb)?9:original[i]);
}

// DRV2 read-only diagnostic, based on the T733 kernel's rpmh-rsc.c.
// Only the two active TCS banks are part of this snapshot.
#pragma once
#include <stdint.h>
namespace t733 {
struct SlotView {
    uint32_t control, status, enabled, wait, addr[3], vote[3], commands[8];
};
struct RscView {
    uint32_t config, irqEnable, irqBefore, irqAfter;
    SlotView slots[2];
};
inline bool readRsc(const volatile uint32_t *r, unsigned bytes, RscView &v) {
    if (!r || bytes!=0x10000) return false;
    v.config=r[12/4];
    if (((v.config>>12)&63)<2 || (v.config>>27)<8) return false;
    v.irqEnable=r[0xd00/4];
    v.irqBefore=r[0xd04/4];
    for (unsigned i=0;i<2;++i) {
        auto &s=v.slots[i];
        auto *bank=r+(0xd00+672*i)/4;
        s.enabled=bank[0x1c/4];
        s.status=bank[0x18/4];
        s.control=bank[0x14/4];
        s.wait=bank[0x10/4];
        for (unsigned n=0;n<8;++n) s.commands[n]=bank[(0x3c+20*n)/4];
        for (unsigned j=0;j<3;++j) {
            const unsigned offset=(j==2?7:j)*20;
            s.addr[j]=bank[(0x34+offset)/4];
            s.vote[j]=bank[(0x38+offset)/4];
        }
    }
    v.irqAfter=r[0xd04/4];
    return true;
}
}

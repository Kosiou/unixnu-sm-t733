// SM7325 DRV2. One transaction per fresh triplet on active TCS1.
// No shared IRQ enable writes, no commands on the GPU bank.
#pragma once
#include <stdint.h>
namespace t733 {
struct EqualResult {
    unsigned submitted, complete, late, cleaned, intact, polls;
    uint32_t cmd[3], irqSeen, mask, status, enable, wait, ctrl, irq;
    const char *reason;
};
namespace equal {
constexpr unsigned gpu=0xd00, bank=gpu+672, irq=gpu+4, ack=gpu+8;
constexpr unsigned wait=bank+16, ctrl=bank+20, status=bank+24, enable=bank+28;
constexpr unsigned mode=1u<<16, trigger=mode|(1u<<24);
constexpr unsigned field(unsigned i, unsigned j) { return bank+0x30+20*i+4*j; }
constexpr unsigned gpuIndex[]={0,1,7};
constexpr uint32_t address[]={0x30010,0x30000,0x300b0}, value[]={2,2,3};
template<class IO> bool peer(IO &io) {
    if (!io.ready() || io.read(12)!=0x800c8104 || io.read(gpu)!=1 ||
        io.read(gpu+0x1c) || io.read(gpu+0x18)!=1 ||
        io.read(gpu+0x14)!=trigger || io.read(gpu+0x10)!=255) return false;
    for (unsigned i=0;i<8;++i)
        if (io.read(gpu+0x3c+20*i)!=0x10101) return false;
    for (unsigned i=0;i<3;++i) {
        const unsigned a=gpu+0x34+20*gpuIndex[i];
        if (io.read(a)!=address[i] || io.read(a+4)!=value[i]) return false;
    }
    return true;
}
template<unsigned First,class IO> bool fresh(IO &io) {
    if (io.read(status)!=1 || io.read(irq)) return false;
    for (unsigned i=0;i<3;++i) if (io.read(field(First+i,3))) return false;
    return true;
}
template<class IO> bool put(IO &io,unsigned off,uint32_t v) {
    io.write(off,v);
    for (unsigned i=0;i<10;++i) {
        if (io.read(off)==v) return true;
        io.pause();
    }
    return io.read(off)==v;
}
template<unsigned First, class IO> void transact(IO &io,EqualResult &r) {
    static_assert(First==0 || First==3 || First==6, "unknown TCS1 triplet");
    constexpr unsigned bits=7u<<First;
    // Only the middle triplet may raise requests. Its caller validates CMD DB.
    constexpr unsigned mx=First==3?8:2, cx=First==3?6:2;
    r.reason="baseline";
    if (!peer(io) || !fresh<First>(io) || io.read(enable) || io.read(wait) || io.read(ctrl)) return;
    uint32_t saved[3][3];
    const uint32_t want[3][3]={{0x10108,address[0],mx},
                               {0x10108,address[1],cx},
                               {0x10108,address[2],value[2]}};
    for (unsigned i=0;i<3;++i)
        for (unsigned j=0;j<3;++j) {
            saved[i][j]=io.read(field(First+i,j));
            if (saved[i][j]) return;
        }
    if (!peer(io) || !fresh<First>(io) || io.read(enable) || io.read(wait) || io.read(ctrl)) return;
    // A pre-trigger failure can only undo our own programming on an idle slot.
    auto cleanup=[&]() -> bool {
        const unsigned c=io.read(ctrl), e=io.read(enable), w=io.read(wait);
        if (io.read(status)!=1 || (e && e!=bits) || (w && w!=bits) ||
            (r.submitted ? (c!=trigger || e!=bits || w!=bits) : (c && c!=mode))) return false;
        for (unsigned i=0;i<3;++i)
            for (unsigned j=0;j<3;++j) {
                const auto x=io.read(field(First+i,j));
                if (x!=want[i][j] && (r.submitted || x!=saved[i][j])) return false;
            }
        // Clear trigger synchronously before clearing AMC mode.
        if (c==trigger && !put(io,ctrl,mode)) return false;
        if (c && !put(io,ctrl,0)) return false;
        if (e && !put(io,enable,0)) return false;
        if (w && !put(io,wait,0)) return false;
        if (r.submitted && (io.read(irq)&2)) io.write(ack,2);
        for (unsigned i=0;i<3;++i)
            for (unsigned j=0;j<3;++j)
                if (!put(io,field(First+i,j),saved[i][j])) return false;
        return io.read(status)==1 && !(io.read(irq)&2) &&
               !io.read(enable) && !io.read(wait) && !io.read(ctrl);
    };
    r.reason="program";
    bool ok=put(io,ctrl,mode);
    for (unsigned i=0;ok && i<3;++i)
        for (unsigned j=0;ok && j<3;++j) ok=put(io,field(First+i,j),want[i][j]);
    if (!ok || !put(io,wait,bits) || !put(io,enable,bits) || !peer(io) ||
        !fresh<First>(io) || io.read(ctrl)!=mode || io.read(enable)!=bits || io.read(wait)!=bits) {
        r.cleaned=cleanup();
        return;
    }
    r.submitted=1;
    io.write(ctrl,trigger);
    r.reason="timeout";
    // 100 ms nominal wait plus a bounded drain window. Never clear live commands.
    for (unsigned n=0;n<=500;++n) {
        r.polls=n+1;
        r.irqSeen|=io.read(irq);
        bool finished=true;
        for (unsigned i=0;i<3;++i) {
            r.cmd[i]=io.read(field(First+i,3));
            if ((r.cmd[i]&0x10100)!=0x10100) finished=false;
        }
        if (finished && io.read(status)==1) {
            r.irqSeen|=io.read(irq);
            r.complete=1;
            r.late=n>=100;
            r.reason=r.late?"late":"complete";
            r.cleaned=cleanup();
            return;
        }
        if (n!=500) io.pause();
    }
}
template<unsigned First=0,class IO> EqualResult test(IO &io) {
    EqualResult r{};
    transact<First>(io,r);
    r.mask=io.read(gpu); r.irq=io.read(irq);
    r.ctrl=io.read(ctrl); r.enable=io.read(enable); r.wait=io.read(wait);
    r.status=io.read(status); r.intact=peer(io);
    return r;
}
}
}

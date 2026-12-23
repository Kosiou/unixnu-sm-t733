// WPSS07. DRV2 active TCS1 only. Always reserve the proven first triplet for return.
#pragma once
#include "EqualVote.h"
#include "Link.h"
namespace t733 {
namespace rails {
struct Cycle {
    EqualResult guard, raise, restore;
    unsigned restored, safe, success, retry;
};
inline bool expected(const Resources &a) {
    return a.mx.addr==equal::address[0] && a.mx.level==8 &&
           a.cx.addr==equal::address[1] && a.cx.level==6 &&
           a.xo.addr==equal::address[2] && a.xo.level==3;
}
template<class IO> bool unused(IO &io,unsigned count) {
    if (!equal::peer(io) || io.read(equal::status)!=1 || io.read(equal::enable) ||
        io.read(equal::ctrl) || io.read(equal::wait) || io.read(equal::irq)) return false;
    for (unsigned i=0;i<count;++i)
        for (unsigned j=0;j<4;++j)
            if (io.read(equal::field(i,j))) return false;
    return true;
}
inline bool valid(const EqualResult &r) {
    return r.submitted && r.complete && r.cleaned && r.intact && !r.late &&
           !(r.irqSeen&~2u) && r.mask==1 && !r.irq && r.status==1 &&
           !r.enable && !r.wait && !r.ctrl;
}
template<class IO,class Active> Cycle withVotes(IO &io,const Resources &a,Active active) {
    Cycle c{};
    if (!expected(a) || !unused(io,9)) return c;
    c.guard=equal::test<6>(io);
    if (!valid(c.guard) || !unused(io,6)) {
        c.safe=c.guard.cleaned && c.guard.intact;
        return c;
    }
    c.raise=equal::test<3>(io);
    if (!c.raise.submitted) { c.safe=c.raise.cleaned && c.raise.intact; return c; }
    // Even late completion needs a return vote. Do not touch a busy or foreign TCS.
    if (!c.raise.complete || !c.raise.cleaned || !unused(io,3)) return c;
    if (valid(c.raise) && !active()) return c;
    if (!unused(io,3)) return c;
    c.restore=equal::test<0>(io);
    // Retry programming only when no trigger was sent and all fields were restored.
    if (!c.restore.submitted && c.restore.cleaned && unused(io,3)) {
        c.retry=1;
        c.restore=equal::test<0>(io);
    }
    c.restored=c.restore.submitted && c.restore.complete;
    c.safe=c.restored && c.restore.cleaned && c.restore.intact &&
           !c.restore.irq && c.restore.mask==1;
    c.success=c.safe && valid(c.raise) && valid(c.restore) && !c.retry;
    return c;
}
template<class IO> Cycle run(IO &io,const Resources &a) {
    return withVotes(io,a,[](){return true;});
}
}
}

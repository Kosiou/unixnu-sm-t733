#pragma once
#include "Link.h"
namespace t733 {
struct Vote { uint32_t mx,cx,xo; };
struct Power {
    volatile uint32_t *rsc,*aop,*send;
    void (*delay)(unsigned);
    Vote before{},boost{};
    unsigned slot=0;
    bool inspect(const Resources &r);
    bool qmp(bool on);
    bool apply(Vote v);
};
enum class Phase : unsigned { Preflight, Notify, Boost, Metadata, Reserve, Copy, Start, Observe, Stop, Restore, Off, Done };
struct Cycle {
    Phase phase;
    bool stopped,restored,off;
};
// After PAS owns the image do not revoke power unless shutdown was acknowledged.
template<class Device> Cycle exercise(Device &d) {
    Cycle c{Phase::Preflight,false,false,false};
    if (!d.valid()) return c;
    c.phase=Phase::Notify;
    if (!d.power.qmp(true)) return c;
    c.phase=Phase::Boost;
    if (d.power.apply(d.power.boost)) {
        c.phase=Phase::Metadata;
        if (d.init()) {
            c.phase=Phase::Reserve;
            if (d.reserve()) {
                c.phase=Phase::Copy;
                if (d.copy()) {
                    c.phase=Phase::Start;
                    if (d.start()) {
                        c.phase=Phase::Observe;
                        d.observe();
                    }
                }
            }
            if (!d.stop()) { c.phase=Phase::Stop; return c; }
            c.stopped=true;
        }
    }
    c.restored=d.power.apply(d.power.before);
    c.off=d.power.qmp(false);
    if (!c.restored) c.phase=Phase::Restore;
    else if (!c.off) c.phase=Phase::Off;
    else if (c.phase==Phase::Observe) c.phase=Phase::Done;
    return c;
}
}

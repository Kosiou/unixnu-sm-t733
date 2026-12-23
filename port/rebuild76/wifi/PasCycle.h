// WPSS08: only acquire PAS ownership between the validated raise and return votes.
#pragma once
#include "RailCycle.h"
namespace t733 {
namespace trial {
struct Report {
    rails::Cycle cycle;
    unsigned valid, notified, init, reserved, copied, started, stopped, off, safe;
    const char *stage;
};
template<class Device,class IO,class Observe> Report runGuarded(Device &d,IO &io,const Resources &db,Observe observe) {
    Report r{};
    r.stage="preflight";
    if (!rails::expected(db) || !rails::unused(io,9) || !d.idle()) return r;
    r.valid=1;
    r.stage="notify";
    if (!d.power.qmp(true)) return r;
    r.notified=1;
    r.stage="rails";
    auto active=[&]() -> bool {
        r.stage="peer";
        if (!d.idle()) return true;
        r.stage="metadata";
        if (!d.init()) {
#if WPSS_VERSION >= 9
            return !d.pending;
#else
            return true;
#endif
        }
        r.init=1;
        r.stage="reserve";
        if (d.reserve()) {
            r.reserved=1;
            r.stage="copy";
            if (d.copy()) {
                r.copied=1;
                r.stage="auth";
                if (d.start()) {
                    r.started=1;
                    r.stage="observe";
                    // A live client may still own DMA or require GLINK for its
                    // final transaction. No PAS stop until ownership is clear.
                    if(!observe())return false;
                }
            }
        }
        // Never revoke power or send load_state=off without PAS shutdown acknowledgement.
#if WPSS_VERSION >= 9
        if (d.pending) return false;
#endif
        r.stopped=d.stop();
        return r.stopped;
    };
    r.cycle=rails::withVotes(io,db,active);
#if WPSS_VERSION >= 9
    // A suspended transaction has no final result. Do not issue another PAS request.
    if (d.pending) return r;
#endif
    if (r.init && !r.stopped) return r;
    r.off=d.power.qmp(false);
    r.safe=r.cycle.safe && r.off;
    return r;
}
template<class Device,class IO> Report run(Device &d,IO &io,const Resources &db) {
    return runGuarded(d,io,db,[&](){d.observe();return true;});
}
struct Samples {
    unsigned observed,queues,ready,fault,queued,responded,stable;
    bool accept(SmemResult status,const WpssState &s) {
        ++observed;
        if (status!=SmemResult::Ok) {stable=0;return false;}
        responded|=s.inbound.length!=0 || s.rx.length!=0;
        queues|=s.queuesPresent();
        fault|=(s.peer.kernel&1) || (s.peer.wlan&3) || (s.peer.flags&1);
        if (s.queuedRx>queued) queued=s.queuedRx;
        if (s.inbound.length>=340 && s.peer.ready() && s.queuesPresent() && !fault) ++stable;
        else stable=0;
        ready=stable>=2;
        return fault || ready;
    }
};
}
}

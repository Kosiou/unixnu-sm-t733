#pragma once
#include "AthController.h"
#include "AthReturn.h"
#include "Ipcrtr.h"
#include <sys/errno.h>
namespace t733::glink {
// Single caller, allocated beside the channel on the heap. The platform
// must keep servicing poll() on that thread while the controller sleeps.
// Returned means the QMI client and GLINK are done, not that PAS is off.
enum class RunState { NotStarted, Running, Serving, Draining, Returned, Failed };
struct AthRunner {
    RunState state=RunState::NotStarted;
    QueryChannel *channel=nullptr;
    int error=0;
    bool drained=false;
    uint64_t began=0,drainStart=0,last=0,controlWindow=0;
    static constexpr uint64_t second=1000000000ULL;
    RunState fail(int code){
        if(!error)error=code;
        if(channel)t733_driver_stop(error);
        return state=RunState::Failed;
    }
    int begin(QueryChannel &c,AthProvision &session,const Probe &probe,uint64_t now){
        if(state!=RunState::NotStarted)return EBUSY;
        if(!probe.negotiated() || !probe.ipcrtr || !probe.cid || !now ||
           c.failed || c.remote || c.queries.driver || !c.queries.bind(session)){
            fail(EINVAL);return error;
        }
        int rc=t733_driver_start();
        if(rc){fail(rc);return error;}
        channel=&c;
        began=last=now;
        state=RunState::Running;
        return 0;
    }
    void stop(int reason=0){
        if(state==RunState::Running || state==RunState::Serving){
            if(reason && !error)error=reason;
            if(state==RunState::Serving && channel)
                channel->packets=channel->reuseAcks=0; // reserve a bounded drain window
            t733_driver_stop(reason);
            drainStart=last;
            state=RunState::Draining;
        }
    }
    template<class Bus> RunState poll(Bus &io,const WpssState &base,const WpssState &s,
                                     const Probe &probe,uint64_t now){
        if(state==RunState::Failed || state==RunState::Returned || !channel)return state;
        if(now<last)return fail(EINVAL);
        last=now;
        const auto status=t733_driver_status();
        if(status.phase==T733_UNUSED)return fail(EPROTO);
        if(status.error && !error)error=status.error;
        if(status.requested || status.phase==T733_STOPPING || status.phase==T733_RETURNED)
            stop(status.error);
        if(state==RunState::Running && now-began>110*second)stop(ETIMEDOUT);
        if(state==RunState::Draining && now-drainStart>60*second)return fail(ETIMEDOUT);
        // Provisioning and diagnostic sessions keep their finite packet limit.
        // After a successful scan bound control traffic per second, not per boot.
        if(state==RunState::Serving && now-controlWindow>=second){
            controlWindow=now;
            channel->packets=channel->reuseAcks=0;
        }
        const auto action=channel->poll(io,base,s,probe);
        if(action==Action::Stop && !channel->success())return fail(EPROTO);
        const auto phase=channel->queries.driver->phase;
        if(phase==AthProvision::Phase::Failed)return fail(EPROTO);
        // lx_start may request OFF before it reports its startup error.
        // A matching OFF reply is only a protocol milestone. Stop new work
        // but continue pumping GLINK until lx_stop and IRQ teardown return.
        // Keep the error sticky even if hardware cleanup later succeeds.
        if(state==RunState::Running && status.phase==T733_STARTING &&
           phase==AthProvision::Phase::Off && channel->success() &&
           action==Action::Stop && !s.queuedTx && !s.queuedRx)stop(EPROTO);
        if(state==RunState::Running && status.phase==T733_SERVING){
            if(phase!=AthProvision::Phase::Active || !status.channels)return fail(EPROTO);
            state=RunState::Serving;
            controlWindow=now;
            channel->packets=channel->reuseAcks=0;
        }
        // Finish initialization before asking lx_stop for the normal OFF transaction.
        if(state==RunState::Serving && t733_radio_requested()){
            stop();
        }
        if(status.phase==T733_RETURNED){
            if(phase!=AthProvision::Phase::Off)return fail(EPROTO);
            if(action==Action::Stop && channel->success() && !s.queuedTx && !s.queuedRx){
                drained=status.irqStopped;
                if(!drained)return fail(EIO);
                state=error?RunState::Failed:RunState::Returned;
            }
        }else if(channel->success() && state!=RunState::Draining)return fail(EPROTO);
        return state;
    }
};
}

#pragma once
#include "AthRunner.h"
#include "PasCycle.h"
#include "AthDma.h"
namespace t733::ath {
// The board owns these objects for the entire boot, including failure paths.
// setup() and valid() must not attach a DMA route. Only serve() can do so.
// No hardware calls until the boot-wide claim succeeds.
struct Result {
    trial::Report pas{};
    bool claimed=false,quiescent=false,routeOff=false,clean=false,returnReady=false;
    bool beforePower=false,beforeDriver=false;
};
template<class Radio,class IO,class Session>
Result cycle(Radio &d,IO &io,Session &session){
    Result out{};
    // The USB return worker can observe Clean immediately. Submit all
    // stop records first so its accepted reply cannot overtake them.
    const auto finish=[&](){
#ifdef T733_PEN_SUPPLY
#ifdef T733_ADSP_INFO
        if(!d.lpiReleased){
            out.clean=false;
            out.returnReady=false;
        }else
#endif
        if(out.claimed && !d.digitizer.release(io)){
            out.clean=false;
            out.returnReady=false;
        }else if(out.beforePower){
            // No QMP notification, rail vote or PAS call was made. A
            // verified inactive board can return without a fictitious
            // PAS 6 result. It must still report a failed startup.
            out.returnReady=session.inactive();
        }else if(out.beforeDriver && out.returnReady){
            // Only a never-started host with independently verified PAS,
            // routes, rail, IRQ and pen cleanup can take this path.
            out.returnReady=session.noHost();
        }
#endif
#ifdef T733_ADSP_INFO
        if(!d.smemReleased){
            out.clean=false;
            out.returnReady=false;
        }
#endif
#ifdef T733_BT_INFO
        if(!d.btReleased){
            out.clean=false;
            out.returnReady=false;
        }
#endif
#ifdef T733_AMP_INFO
        // Only an outstanding AP vote matters. A skipped read or a
        // mismatched sample has no transfer to drain.
        if(!d.ampReleased){
            out.clean=false;
            out.returnReady=false;
        }
#endif
        session.report(out);
        if(out.claimed)t733_radio_finish(out.returnReady);
        return out;
    };
    if(!t733_radio_claim())return finish();
    out.claimed=true;
    if(!session.setup())return finish();
    if(!d.valid() || d.pending || t733_driver_status().phase!=T733_UNUSED){
        out.beforePower=true;
        return finish();
    }
    bool returned=false,failedStartup=false;
    auto serve=[&](){
        auto &runner=session.runner;
        session.serve();
#ifdef T733_ADSP_INFO
        d.drainAdsp();
        if(!d.lpiReleased)return false;
#endif
#ifdef T733_BT_INFO
        if(d.bt.pending()){
            d.bt.drain(io);
            d.btReleased=d.bt.safe();
        }
        if(!d.btReleased)return false;
#endif
        const auto status=t733_driver_status();
        // No controller owns the channel. Still require a full PAS shutdown
        // before checking whether the board is available for handoff.
        if(!runner.channel && (status.phase==T733_UNUSED ||
           (status.phase==T733_RETURNED && status.launchFailed && status.error))){
            out.quiescent=true;
#ifdef T733_PEN_SUPPLY
            out.beforeDriver=true;
#endif
            return true;
        }
        if(!runner.drained || !runner.channel || !runner.channel->success() ||
           status.phase!=T733_RETURNED || !status.irqStopped){
            t733_driver_stop(EIO);
            return false;
        }
        out.quiescent=true;
        // A pre-scan failure can leave the system safe for a separate
        // authenticated return. Never promote the failed scan to success.
        failedStartup=runner.state==glink::RunState::Failed && runner.error &&
                      status.error && status.requested && !status.channels && !status.stations &&
                      !status.launchFailed;
        returned=runner.state==glink::RunState::Returned && !runner.error &&
                 !status.error && status.requested && status.channels;
        return true;
    };
    out.pas=trial::runGuarded(d,io,d.dbValues,serve);
    const auto &p=out.pas;
    // valid is set immediately before the first power request.
    out.beforePower=!p.valid;
    if(p.started && out.quiescent && p.stopped && !d.pending){
        out.routeOff=session.detachVerified();
        if(out.routeOff)t733_dma_stop();
    }
    // A late or retried vote can be electrically safe but is not sufficient
    // evidence to continue an unattended test.
    const bool released=p.started && p.stopped && !d.pending && out.quiescent &&
                        p.safe && p.cycle.success && p.cycle.restored && p.off &&
                        out.routeOff && !t733_dma_ready();
    out.clean=returned && released;
    out.returnReady=(returned || failedStartup || out.beforeDriver) && released;
    return finish();
}
}

#define WPSS_VERSION 17
#define T733_ATH_QUERIES
#include "IpcrtrFake.h"
#include "AthCycle.h"
#include "RailMock.h"
#include <cstring>
static const char *scenario;
static bool test(const char *s){return !strcmp(scenario,s);}
static bool startup(){return !strncmp(scenario,"startup-",8);}
static struct t733_driver_status simStatus{};
static bool dma,stopping;
extern "C" struct t733_driver_status t733_driver_status(void){return simStatus;}
extern "C" void t733_driver_stop(int){stopping=true;}
extern "C" int t733_driver_start(void){simStatus.phase=T733_STARTING;return 0;}
extern "C" void t733_dma_stop(void){assert(dma);dma=false;}
extern "C" bool t733_dma_ready(void){return dma;}
static bool ready(){return true;}
static unsigned char rules[24278],board[59900];
struct Device {
    bool pending=false,started=false,off=false;
    Resources dbValues=::db;
    Mock bank;
    struct Power{
        Device &d;
        bool qmp(bool on){
            assert(t733_radio_owned() && !d.started);
            if(!on){assert(t733_radio_request()==T733_RADIO_WAIT);d.off=true;}
            return on || (!test("qmp") && !test("startup-qmp"));
        }
    } power{*this};
    bool valid(){assert(t733_radio_owned());return !test("valid");}
    bool idle(){return true;}
    bool init(){assert(bank.elevated);return true;}
    bool reserve(){return true;}
    bool copy(){return true;}
    bool start(){started=true;return true;}
    bool stop(){
        assert(bank.elevated && started && !pending && t733_radio_requested());
        assert(!test("irq") && !test("live") && !test("queue"));
        if(test("pending") || test("startup-pending"))pending=true;
        if(test("pas") || test("startup-pas") || pending)return false;
        started=false;return true;
    }
};
struct Session {
    Device &dev;
    ::Fake f{};
    AthRunner runner{};
    AthProvision driver{rules,sizeof(rules),board,sizeof(board),ready};
    unsigned reports=0;
    void report(const ath::Result &result){
        if(!result.claimed)return;
        assert(++reports==1 && t733_radio_owned());
        assert(t733_radio_request()==T733_RADIO_WAIT);
        if(result.returnReady)assert(result.quiescent && result.pas.stopped &&
            result.routeOff && !dma && result.pas.off && result.pas.cycle.restored);
    }
    bool setup(){assert(t733_radio_owned());return !test("setup");}
    void serve(){
        assert(dev.started && dev.bank.elevated);
        dma=true;
        assert(t733_radio_request()==T733_RADIO_WAIT);
        if(test("negotiate"))return;
        if(test("thread")){
            simStatus.launchFailed=true;
            simStatus.phase=T733_RETURNED;
            simStatus.error=EAGAIN;
            return;
        }
        assert(!runner.begin(f.c,driver,f.g,1));
        auto &c=f.c;
        f.open();f.intent();f.sent();f.done();f.hello();f.poll();f.checkTx({op(14,1),1});
        f.states();
        assert(runner.poll(f,f.base,f.s,f.g,2)==RunState::Running);
        if(startup()){
            driver.phase=AthProvision::Phase::Off;
            c.queries.announced=true;
            f.states();
            assert(runner.poll(f,f.base,f.s,f.g,3)==RunState::Draining && stopping);
            assert(dev.started && dma && dev.bank.elevated);
            simStatus.phase=T733_RETURNED;
            simStatus.irqStopped=!test("startup-irq");
            simStatus.requested=!test("startup-unrequested");
            simStatus.channels=test("startup-channels")?1:0;
            simStatus.stations=test("startup-stations")?1:0;
            simStatus.error=test("startup-noerror")?0:EIO;
            f.states();
            assert(runner.poll(f,f.base,f.s,f.g,4)==RunState::Failed && runner.error==EPROTO);
            return;
        }
        simStatus.phase=T733_SERVING;simStatus.channels=1;
        driver.phase=AthProvision::Phase::Active;
        f.states();
        assert(runner.poll(f,f.base,f.s,f.g,3)==RunState::Draining && stopping);
        assert(t733_radio_request()==T733_RADIO_WAIT);
        if(test("live"))return;
        simStatus.phase=T733_RETURNED;simStatus.irqStopped=!test("irq");
        simStatus.requested=true;
        if(test("error"))simStatus.error=EIO;
        if(test("queue"))return;
        driver.phase=AthProvision::Phase::Off;
        c.queries.announced=true;
        f.states();
        runner.poll(f,f.base,f.s,f.g,4);
        assert(t733_radio_request()==T733_RADIO_WAIT);
    }
    bool detachVerified(){
        assert(dev.off && !dev.started && !dev.pending && dma);
        assert(t733_radio_request()==T733_RADIO_WAIT);
        return !test("dma") && !test("startup-dma");
    }
};
int main(int argc,char **argv){
    assert(argc==2);
    scenario=argv[1];
    Device dev;
    Session session{dev};
    if(test("early"))assert(t733_radio_request()==T733_RADIO_SAFE);
    if(test("rail") || test("startup-rail"))dev.bank.delay[2]=501;
    if(test("late") || test("startup-late"))dev.bank.delay[2]=110;
    auto result=ath::cycle(dev,dev.bank,session);
    assert(result.clean==test("ok"));
    assert(result.returnReady==(test("ok")||test("startup-off")));
    if(test("startup-off"))
        assert(result.quiescent && result.routeOff && result.pas.stopped && result.pas.off &&
               result.pas.cycle.restored && !result.clean && !dma);
    assert(t733_radio_request()==((test("ok")||test("early")||test("startup-off"))?T733_RADIO_SAFE:T733_RADIO_FAULT));
    assert(!ath::cycle(dev,dev.bank,session).claimed);
    assert(session.reports==unsigned(!test("early")));
    if(test("early")||test("valid")||test("setup"))assert(!dev.bank.sent && !dma);
    else if(test("startup-irq")||test("startup-pas")||test("startup-pending")||test("pas")||test("pending")||test("queue")||test("live")||test("irq"))
        assert(dev.started && !dev.off && dev.bank.elevated && dma);
    else assert(!dev.started && dev.off && dma==(test("dma")||test("startup-dma")));
}

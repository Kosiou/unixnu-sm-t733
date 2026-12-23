#define WPSS_VERSION 17
#define T733_ATH_QUERIES
#include "IpcrtrFake.h"
#include "AthRunner.h"
static struct t733_driver_status simulated{};
static int stops,starts;
extern "C" struct t733_driver_status t733_driver_status(void){return simulated;}
extern "C" int t733_driver_start(void){++starts;simulated.phase=T733_STARTING;return 0;}
extern "C" void t733_driver_stop(int e){++stops;simulated.requested=true;simulated.error=e;}
static bool ready(){return true;}
static unsigned char db[24278],board[59900];
struct Fixture {
    Fake f;
    AthRunner run;
    AthProvision driver{db,sizeof(db),board,sizeof(board),ready};
    Fixture(){
        simulated={};starts=stops=0;
        assert(!run.begin(f.c,driver,f.g,100) && starts==1);
        assert(run.begin(f.c,driver,f.g,101)==EBUSY && starts==1);
    }
    RunState poll(uint64_t time){
        f.states();
        return run.poll(f,f.base,f.s,f.g,time);
    }
    void finish(){
        driver.phase=AthProvision::Phase::Off;
        auto &c=f.c;
        c.opened=c.offered=c.available=c.hello=c.received=c.complete=c.drained=1;
        c.queries.announced=true;
        f.at(d+8)=f.at(d+12);f.drain();
    }
};
int main(){
    {
        Fixture x;
        x.f.open();x.f.intent();x.f.sent();x.f.done();x.f.hello();x.f.poll();x.f.checkTx({op(14,1),1});
        assert(x.poll(101)==RunState::Running);
        x.finish();
        assert(x.poll(102)==RunState::Draining && stops==1 && x.run.error==EPROTO && !x.run.drained);
        assert(x.poll(103)==RunState::Draining && stops==1);
        simulated.phase=T733_RETURNED;
        simulated.irqStopped=true;
        assert(x.poll(104)==RunState::Failed && x.run.drained && x.run.error==EPROTO);
    }
    {
        Fixture x;
        x.f.open();x.f.intent();x.f.sent();x.f.done();x.f.hello();x.f.poll();x.f.checkTx({op(14,1),1});
        assert(x.poll(101)==RunState::Running);
        x.finish();
        assert(x.poll(102)==RunState::Draining);
        assert(x.poll(61*AthRunner::second)==RunState::Failed && !x.run.drained);
    }
    {
        Fixture x;
        x.f.open();x.f.intent();x.f.sent();x.f.done();x.f.hello();x.f.poll();x.f.checkTx({op(14,1),1});
        assert(x.poll(101)==RunState::Running);
        x.finish();
        assert(x.poll(102)==RunState::Draining);
        simulated.phase=T733_RETURNED;
        simulated.irqStopped=false;
        assert(x.poll(104)==RunState::Failed && !x.run.drained);
    }
    {
        Fixture x;
        auto &f=x.f;
        f.open();f.intent();f.sent();f.done();f.hello();f.poll();f.checkTx({op(14,1),1});
        x.driver.phase=AthProvision::Phase::Active;
        simulated.phase=T733_SERVING;simulated.channels=3;
        auto ask=[&](uint64_t now){
            f.push({op(7,2),128});
            assert(x.poll(now)==RunState::Serving);
            f.checkTx({op(8,1),1});
        };
        for(unsigned window=1;window<=8;++window)
            for(unsigned count=0;count<40;++count)ask(window*AthRunner::second+count);
        for(unsigned count=0;count<64;++count)ask(9*AthRunner::second+count);
        f.push({op(7,2),128});
        assert(x.poll(9*AthRunner::second+64)==RunState::Failed);
        assert(!strcmp(f.c.reason,"intent_limit") && stops==1);
    }
    {
        Fixture x;
        assert(x.poll(101)==RunState::Running);
        x.driver.phase=AthProvision::Phase::Active;
        simulated.phase=T733_SERVING;simulated.channels=3;
        assert(x.poll(102)==RunState::Serving);
        assert(t733_radio_claim() && t733_radio_request()==T733_RADIO_WAIT);
        assert(x.poll(103)==RunState::Draining);
        x.run.stop();x.run.stop();
        assert(stops==1 && x.poll(103)==RunState::Draining);
        x.finish();
        assert(x.poll(104)==RunState::Draining);
        simulated.phase=T733_RETURNED;simulated.irqStopped=true;
        assert(x.poll(105)==RunState::Returned && !x.run.error);
        assert(t733_radio_request()==T733_RADIO_WAIT); // PAS not stopped yet
        t733_radio_finish(true);
        assert(t733_radio_request()==T733_RADIO_SAFE);
    }
    {
        Fixture x;
        x.run.stop();x.finish();
        simulated.phase=T733_RETURNED;simulated.irqStopped=true;
        x.f.at(d+4)^=8;
        assert(x.poll(103)==RunState::Failed && x.run.error==EPROTO);
    }
    {
        Fixture x;
        simulated.phase=T733_RETURNED;simulated.irqStopped=true;
        assert(x.poll(101)==RunState::Failed && x.run.error==EPROTO);
    }
    {
        Fixture x;
        simulated.phase=T733_SERVING;simulated.channels=3;
        assert(x.poll(101)==RunState::Failed);
    }
    {
        Fixture x;
        assert(x.poll(111*AthRunner::second)==RunState::Draining && x.run.error==ETIMEDOUT);
        assert(x.poll(172*AthRunner::second)==RunState::Failed && x.run.error==ETIMEDOUT);
    }
    {
        Fixture x;
        assert(x.poll(99)==RunState::Failed && x.run.error==EINVAL);
    }
    {
        Fixture x;
        x.f.at(d+4)=0xff;
        assert(x.poll(101)==RunState::Failed && stops==1);
        assert(x.poll(102)==RunState::Failed && stops==1);
    }
}

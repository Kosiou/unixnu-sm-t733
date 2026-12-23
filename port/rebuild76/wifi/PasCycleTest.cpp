#include "PasCycle.h"
#include "RailMock.h"
#include <string>
namespace {
struct Fake {
    struct P {
        Fake *d;
        bool qmp(bool on) {
            if (on) assert(d->m.sent==0);
            else assert(!d->owned);
            return d->step(on?'n':'f');
        }
    } power{this};
    Mock m;
    std::string log;
    char fail=0;
    bool owned=false, pending=false;
    char suspend=0;
    bool step(char c) {assert(!pending); log+=c; pending=c==suspend; return !pending && c!=fail;}
    bool idle() {return step(m.sent==0?'v':'p');}
    bool init() {
        assert(m.sent==2 && m.elevated && !owned);
        owned=step('i');return owned;
    }
    bool reserve(){assert(owned);return step('m');}
    bool copy(){assert(owned);return step('c');}
    bool start(){assert(owned);return step('a');}
    void observe(){assert(owned);step('o');}
    bool stop(){assert(owned && m.elevated && m.sent==2);owned=!step('s');return !owned;}
    trial::Report run(){return trial::run(*this,m,db);}
};
void path(char fail,const char *log,bool safe,bool started) {
    Fake d;d.fail=fail;const auto r=d.run();
    assert(d.log==log && r.safe==safe && r.started==started);
    assert(!r.started || (r.init && r.reserved && r.copied));
    if (fail=='s') assert(!r.stopped && !r.off && !r.cycle.restored && d.owned && d.m.elevated);
    else assert(!d.owned && !d.m.elevated);
    if (r.init && fail!='s') assert(r.stopped && r.cycle.restored);
}
void samples() {
    using S=SmemResult;
    WpssState a{};
    trial::Samples t{};
    assert(!t.accept(S::Ok,a) && !t.responded);
    a.inbound.length=340;a.peer={0,0,3,2,0};
    assert(!t.accept(S::Ok,a) && t.responded && !t.queues);
    a.descriptor.length=32;a.tx.length=a.rx.length=16384;a.queuedRx=16;
    assert(!t.accept(S::Ok,a) && !t.ready);
    assert(!t.accept(S::Changing,a) && !t.ready);
    assert(!t.accept(S::Ok,a) && !t.ready);
    assert(t.accept(S::Ok,a) && t.ready && t.queues && t.queued==16 && !t.fault);
    for(unsigned i=0;i<4;++i){
        auto bad=a;trial::Samples x{};
        if(i==0)bad.peer.kernel|=1;
        if(i==1)bad.peer.flags|=1;
        if(i>=2)bad.peer.wlan|=1<<(i-2);
        assert(x.accept(S::Ok,bad) && x.fault && !x.ready);
    }
    trial::Samples y{};
    a.peer.present=1;
    for(unsigned i=0;i<200;++i) assert(!y.accept(S::Ok,a) && !y.ready);
}
}
int main(){
    path(0,"vnpimcaosf",true,true);
    path('v',"v",false,false);
    path('n',"vn",false,false);
    path('p',"vnpf",true,false);
    path('i',"vnpif",true,false);
    path('m',"vnpimsf",true,false);
    path('c',"vnpimcsf",true,false);
    path('a',"vnpimcasf",true,false);
    path('s',"vnpimcaos",false,true);
    path('f',"vnpimcaosf",false,true);
    for(unsigned i=0;i<3;++i) for(unsigned delay=1;delay<=501;++delay) {
        Fake d;d.m.delay[i]=delay;
        auto r=d.run();
        assert(!d.owned && r.safe==(delay<=500));
        assert(r.started==(i==2 || delay<100));
        assert(r.cycle.success==(delay<100));
        if(r.started)assert(r.stopped);
        if(i==1 && delay>=100 && delay<=500)assert(r.cycle.restored && !r.started);
    }
    for(unsigned i=1;i<=3;++i) {
        Fake d;d.m.held=i;auto r=d.run();
        assert(!r.safe && !d.owned && r.started==(i==3));
    }
#if WPSS_VERSION >= 9
    for(char op:std::string("imas")) {
        Fake d; d.suspend=op;
        const auto r=d.run();
        assert(d.pending && d.log.back()==op && !r.safe && !r.off);
        assert(!r.cycle.restored && !r.stopped && d.m.elevated && d.m.sent==2);
    }
#endif
    samples();
}

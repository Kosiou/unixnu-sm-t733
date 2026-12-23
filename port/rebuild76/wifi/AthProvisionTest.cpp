#define WPSS_VERSION 17
#define T733_ATH_QUERIES
#include "IpcrtrFake.h"
#include "AthRunner.h"
#include <cstring>
#include "ce-fixture.h"
extern "C" {
void start_client(void);
void send_data(unsigned,const uint8_t *,unsigned);
void end_query(bool);
void close_client(void);
unsigned map_count(void);
unsigned notifications(void);
void *lx_os_map_registers(unsigned long long,unsigned long);
}
// Drive the actual runner over the provisioner's GLINK queue. Only the
// asynchronous Linux thread and IRQ completion timestamps are simulated.
static struct t733_driver_status worker{};
static unsigned stop_requests;
extern "C" struct t733_driver_status t733_driver_status(void){return worker;}
extern "C" int t733_driver_start(void){
    assert(worker.phase==T733_UNUSED);
    worker.phase=T733_STARTING;
    return 0;
}
extern "C" void t733_driver_stop(int reason){
    ++stop_requests;
    worker.requested=true;
    if(!worker.error)worker.error=reason;
}
using Bytes=std::vector<uint8_t>;
static bool ready=true;
static bool hardware(){return ready;}
static void append(Bytes &b,unsigned tag,unsigned v,unsigned n){
    assert(n<=8);
    b.insert(b.end(),{uint8_t(tag),uint8_t(n),0});
    for(unsigned i=0;i<n;++i)b.push_back(uint8_t(uint64_t(v)>>(i*8)));
}
static void inject(Fake &f,Bytes rx,bool confirm){
    unsigned n=rx.size();
    rx[5]=uint8_t(n-7);rx[6]=uint8_t((n-7)>>8);
    f.push({op(9,2),5,32+((n+3)&~3u),0,1,1,13,10,unsigned(confirm),n,1,0x4000});
    rx.resize((n+7)&~7u);
    for(unsigned i=0;i<rx.size();i+=8)f.push({Wlfw::get32(&rx[i]),Wlfw::get32(&rx[i+4])});
    f.poll();
    if(!f.c.failed)f.checkTx({op(14,1),5});
}
int main(int argc,char **argv){
    assert(argc==2);
    auto test=[&](const char *s){return !strcmp(argv[1],s);};
    auto window=[](){return lx_os_map_registers(0x61e00000,0x200000);};
    Bytes db(24278,0x6a),board(59900,0x3b);
    AthProvision driver(db.data(),db.size(),board.data(),board.size(),hardware);
    Fake f;
    start_client();
    const bool drain=test("off-start") || test("off-late") || test("off-irq") ||
                     test("off-timeout") || test("off-return") || test("off-owner");
    AthRunner runner{};
    uint64_t tick=1;
    auto poll=[&](){
        f.states();
        return runner.poll(f,f.base,f.s,f.g,++tick);
    };
    if(drain){
        assert(t733_radio_claim());
        assert(runner.begin(f.c,driver,f.g,tick)==0);
        assert(runner.state==RunState::Running && worker.phase==T733_STARTING);
    }else assert(f.c.queries.bind(driver));
    assert(!f.c.queries.bind(driver));
    f.open();f.intent();f.sent();f.done();
    f.hello();f.poll();f.checkTx({op(14,1),1});
    f.push({op(9,2),3,52,0,1,4,13,ctrl,0,20,1,ctrl,4,0x45,0x301,13,10,0});
    f.poll();f.checkTx({op(14,1),3});
    assert(f.c.queries.announced);
    unsigned seq=0;
    auto exchange=[&](unsigned msg,Bytes body,bool reject=false){
        const auto id=uint8_t(++seq);
        send_data(msg,body.data(),body.size());
        f.poll();
        if(!f.c.failed && id==5){
            // Defer without consuming twice until a large enough intent appears.
            f.states();assert(!f.s.queuedTx && driver.pending);
            f.push({op(5,2),1,8320,37});f.poll();f.poll();
        }
        if(f.c.failed){
            f.states();assert(reject && !f.s.queuedTx && !map_count());
            end_query(false);return false;
        }
        f.states();
        const unsigned n=7+body.size(),bytes=32+((n+3)&~3u);
        const unsigned slot=bytes>2048?37:33;
        auto word=[&](unsigned i){return f.at(t+((f.at(d)+i*4)&mask));};
        assert(f.s.queuedTx==16+((bytes+7)&~7u) && word(0)==op(9,1));
        assert(word(1)==slot && word(2)==bytes && !word(3) && word(9)==n && word(11)==10);
        assert(word(12)==((msg<<24)|(unsigned(id)<<8)));
        for(unsigned i=55;i<f.s.queuedTx;++i)
            assert(uint8_t(word(i/4)>>(8*(i%4)))==(i-55<body.size()?body[i-55]:0));
        f.drain();
        auto done=[&](){f.push({op(14,2),slot});f.poll();};
        if(id%2)done();
        if(id==18 && test("early"))inject(f,{4,0,0,0x38,0,0,0},false);
        Bytes rx{2,id,0,uint8_t(msg),0,0,0,2,4,0,0,0,0,0};
        if(msg==0x24){
            append(rx,16,1,8);append(rx,18,~0u,4);append(rx,22,949,4);
        }
        if(msg==0x4c){
            append(rx,16,test("bar")?0x61e01000:0x61e00000,8);append(rx,17,0x200000,4);
        }
        if(msg==0x22 && body[3]==0 && test("deny"))rx[10]=1;
        if(msg==0x22 && body[3]==0 && test("lost"))ready=false;
        inject(f,rx,true);
        if(f.c.failed){assert(reject && !map_count());end_query(false);return false;}
        assert(!reject);
        end_query(true);
        if(!(id%2))done();
        f.poll();f.checkTx({op(9,1),33,52,0,1,7,1,0x4000,0,20,13,10,7,1,0x4000,0,0,0});
        if(drain && id==23){
            // OFF has a valid response but its resume packet is not yet
            // acknowledged. Only the production poller advances the tail.
            assert(driver.phase==AthProvision::Phase::Off && !window());
            assert(f.c.queries.busy && !f.c.success() && !runner.drained);
            const auto expected=test("off-return")?RunState::Draining:RunState::Running;
            assert(poll()==expected && !runner.drained);
            f.push({op(14,2),33});
            assert(poll()==expected && !runner.drained && !f.c.success());
        }else f.done();
        return true;
    };
    auto run=[&](){
        if(test("unsolicited")){
            inject(f,{4,0,0,0x21,0,0,0},false);
            assert(f.c.failed && !notifications());return;
        }
        Bytes reg,host;
        append(reg,16,1,1);append(reg,21,0x4b4e454c,4);append(reg,24,1,1);append(reg,27,1,1);
        append(host,16,1,4);append(host,20,1,1);append(host,26,0,1);append(host,28,0,1);
        exchange(0x20,reg);exchange(0x34,host);exchange(0x24,{});
        if(!exchange(0x4c,{},test("bar")))return;
        for(auto *file:{&db,&board}){
            for(unsigned off=0,seg=0;off<file->size();++seg){
                unsigned left=file->size()-off,n=left<6144?left:6144;
                Bytes req;
                append(req,1,1,1);append(req,16,255,4);append(req,17,left,4);append(req,18,seg,4);
                req.insert(req.end(),{19,uint8_t(n+2),uint8_t((n+2)>>8),uint8_t(n),uint8_t(n>>8)});
                req.insert(req.end(),file->begin()+off,file->begin()+off+n);
                append(req,20,n==left,1);append(req,21,file==&db?4:1,1);
                if(test("payload"))req[55]^=1;
                if(!exchange(0x25,req,test("payload")))return;
                off+=n;
            }
        }
        assert(!map_count() && !window());
        auto mode=[](unsigned value){Bytes q;append(q,1,value,4);append(q,16,0,1);return q;};
        if(test("noinit")){exchange(0x22,mode(7),true);return;}
        if(!test("early"))inject(f,{4,0,0,0x38,0,0,0},false);
        assert(notifications()==1);
        exchange(0x22,mode(7));
        if(test("noready")){exchange(0x2f,{16,1,0,1},true);return;}
        inject(f,{4,0,0,0x3e,0,0,0},false);
        inject(f,{4,0,0,0x21,0,0,0},false);
        assert(notifications()==3);
        if(test("duplicate")){
            inject(f,{4,0,0,0x21,0,0,0},false);
            assert(f.c.failed && notifications()==3);return;
        }
        exchange(0x2f,{16,1,0,1});
        if(test("nocfg")){exchange(0x22,mode(0),true);return;}
        Bytes cfg(linux_cfg,linux_cfg+sizeof(linux_cfg));
        Bytes packet(7);
        packet.insert(packet.end(),cfg.begin(),cfg.end());
        assert(AthProvision::config(packet.data(),packet.size()));
        for(unsigned i=7;i<packet.size();++i){
            packet[i]^=1;
            assert(!AthProvision::config(packet.data(),packet.size()));
            packet[i]^=1;
            assert(!AthProvision::config(packet.data(),i));
        }
        if(test("pipe"))cfg[10]^=1;
        if(test("service"))cfg[194]^=1;
        if(test("shadow"))cfg.back()^=1;
        if(!exchange(0x23,cfg,test("pipe")||test("service")||test("shadow")))return;
        assert(!window() && !map_count());
        if(!exchange(0x22,mode(0),test("deny")||test("lost")))return;
        assert(!map_count() && window() && map_count()==1 && window() && map_count()==1);
        if(drain){
            assert(poll()==RunState::Running && !stop_requests);
            if(test("off-return")){
                worker.phase=T733_SERVING;
                worker.channels=3;
                assert(poll()==RunState::Serving);
                assert(t733_radio_request()==T733_RADIO_WAIT);
                assert(poll()==RunState::Draining && stop_requests==1 && !runner.error);
                worker.phase=T733_STOPPING;
            }
        }
        exchange(0x22,mode(4));
        assert(!f.c.success()); // final ACK consumed, no fresh empty descriptor yet
        f.push({13,0}); // delayed READ_NOTIF after the last transaction
        if(drain){
            assert(poll()==(test("off-return")?RunState::Draining:RunState::Running));
            assert(!runner.drained && !f.c.success());
            if(test("off-owner")){
                f.at(d+4)^=8;
                assert(poll()==RunState::Failed && !runner.drained && f.c.failed && !f.c.success());
                return;
            }
            assert(poll()==RunState::Draining && !runner.drained && stop_requests==1);
            assert(runner.error==(test("off-return")?0:EPROTO));
            assert(!window() && f.c.success());
            if(test("off-late")){
                f.push({13,0});
                assert(poll()==RunState::Draining && !runner.drained && !f.c.success());
            }
            if(test("off-timeout")){
                tick+=61*AthRunner::second;
                assert(poll()==RunState::Failed && !runner.drained);
                return;
            }
            worker.phase=T733_RETURNED;
            worker.irqStopped=!test("off-irq");
            assert(poll()==(test("off-return")?RunState::Returned:RunState::Failed));
            assert(runner.drained==worker.irqStopped);
            assert(runner.error==(test("off-return")?0:EPROTO));
            return;
        }
        assert(f.poll()==Action::Wait && !f.c.success());
        assert(f.poll()==Action::Stop);
        assert(!window() && f.c.success() && driver.phase==AthProvision::Phase::Off);
    };
    run();
    if(drain)assert(seq==23 && f.c.queries.resumes==23);
    if(test("off-owner"))assert(f.c.failed && !f.c.success() && !window());
    else if(drain || test("ok") || test("early"))assert(f.c.success() && seq==23 && f.c.queries.resumes==23);
    else assert(f.c.failed && !f.c.success() && !map_count());
    close_client();
}

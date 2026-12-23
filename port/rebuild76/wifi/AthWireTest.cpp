#define WPSS_VERSION 17
#define T733_ATH_QUERIES
#include "IpcrtrFake.h"
#include <cstring>
extern "C" {
void start_client(void);
void send_query(unsigned);
void end_query(bool);
void close_client(void);
}
static void boot(Fake &f){
    f.open();f.intent();f.sent();f.done();
    f.hello();f.poll();f.checkTx({op(14,1),1});
    f.push({op(9,2),3,52,0,1,4,13,ctrl,0,20,1,ctrl,4,0x45,0x301,13,10,0});
    f.poll();f.checkTx({op(14,1),3});
    assert(f.c.queries.announced);
}
static void inject(Fake &f,unsigned id,unsigned msg,bool v3){
    if(v3)f.push({op(9,2),5,32,0,0x10103,14,0xa000d,0x40000001});
    else f.push({op(9,2),5,48,0,1,1,13,10,1,14,1,0x4000});
    f.push({2u|(id<<8)|(msg<<24),0x02000700,4,0});
}
int main(int argc,char **argv){
    assert(argc==2);
    auto scenario=[&](const char *s){return !strcmp(argv[1],s);};
    start_client();
    Fake f;
    boot(f);
    for(unsigned i=0;i<2;++i){
        unsigned msg=scenario("mode")?0x22:i?0x4c:0x24;
        send_query(msg);
        f.poll();
        if(scenario("mode")){
            f.states();
            assert(!f.s.queuedTx && f.c.failed && !f.c.queries.sent);
            end_query(false);break;
        }
        const unsigned id=(f.at(t+((f.at(d)+48)&mask))>>8)&65535;
        f.checkTx({op(9,1),33,40,0,1,1,1,0x4000,0,7,13,10,(id<<8)|(msg<<24),0});
        if(i==0)f.done();
        inject(f,id,scenario("wrong")?msg+1:msg,i==1);
        if(scenario("lost-write"))f.skip=f.writes+1;
        f.poll();
        if(scenario("wrong") || scenario("lost-write")){
            assert(f.c.failed && !f.c.queries.replies);
            end_query(false);break;
        }
        assert(!f.c.failed);
        f.checkTx({op(14,1),5});
        end_query(true);
        if(i==1)f.done();
        f.poll();
        f.checkTx({op(9,1),33,52,0,1,7,1,0x4000,0,20,13,10,7,1,0x4000,0,0,0});
        f.done();
    }
    if(scenario("ok"))assert(f.c.success() && f.c.queries.resumes==2 && f.c.queries.replies==2);
    else assert(f.c.failed && !f.c.success());
    close_client();
}

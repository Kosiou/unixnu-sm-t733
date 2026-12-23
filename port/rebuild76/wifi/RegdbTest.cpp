#include "IpcrtrFake.h"
#include <fstream>
#include <iterator>
#include <cstring>
using Bytes=std::vector<unsigned char>;
static void setup(Fake &b){
    b.open();b.intent();b.sent();b.done();
    b.hello();b.poll();b.checkTx({op(14,1),1});
    b.push({op(5,2),1,8320,11});b.poll();
    auto &w=b.c.fw;
    w.port=10;w.replies=w.acks=w.sent=4;
    w.fields=5;w.chip=1;w.barPresent=1;w.barLow=0x61e00000;w.barSize=0x200000;
    w.cprPresent=true;w.cprMv=949;
    assert(w.ready() && !b.c.success());
}
[[maybe_unused]] static void resume(Fake &b){
    b.push({op(9,2),1,52,0,1,7,13,10,0,20,1,0x4000,7,13,10,0,0,0});
    b.poll();b.checkTx({op(14,1),1});
}
static void answer(Fake &b,unsigned txn,bool confirm){
    b.push({op(9,2),1,48,0,1,1,13,10,confirm,14,1,0x4000,2u|(txn<<8)|(0x25u<<24),0x02000700,4,0});
    b.poll();
}
int main(int argc,char **argv){
    constexpr unsigned count=WPSS_VERSION==20?14:4;
    assert(argc==(count==14?3:2));
    std::ifstream f(argv[1],std::ios::binary);
    Bytes db(std::istreambuf_iterator<char>(f),{});
    assert(db.size()==24278);
    Bytes board;
    if(count==14){
        std::ifstream input(argv[2],std::ios::binary);
        board.assign(std::istreambuf_iterator<char>(input),{});
        assert(board.size()==59900);
    }
    unsigned storage[1560]{};
    for(unsigned mode=0;mode<16;++mode){
        Fake b;setup(b);
        BoardWire wire=count==14?BoardWire(db.data(),db.size(),board.data(),board.size(),255,0,10)
                                :BoardWire(db.data(),db.size(),10);
        assert(!b.c.attach(wire,storage,sizeof storage-1));
        assert(b.c.attach(wire,storage,sizeof storage));
        assert(!b.c.fw.pool.available(1) && !b.c.attach(wire,storage,sizeof storage));
        b.c.head=b.c.previous=b.at(d)=b.at(d+4)=16376;
        unsigned offset=0;
        for(unsigned i=0;i<count;++i){
            if(i==4)offset=0;
            const unsigned n=i==3?5846:i==13?4604:6144;
            b.poll();b.states();
            assert(!b.c.failed && b.s.queuedTx==((n+100u)&~7u));
            for(unsigned j=0;j<b.s.queuedTx/4;++j)assert(b.at(t+((b.at(d)+j*4)&mask))==storage[j]);
            assert(storage[1]==11 && storage[5]==1 && storage[8]==(WPSS_VERSION==18 && i==0));

            auto *p=reinterpret_cast<unsigned char *>(storage)+48;
            assert(p[0]==0 && p[1]==5+i && p[3]==0x25 && p[44+n]==(i<4?4:1));
            assert(!memcmp(p+37,(i<4?db:board).data()+offset,n));
            offset+=n;b.drain();
            auto delivered=[&](){b.push({op((mode&8)?6:14,2),11});b.poll();};
            if(WPSS_VERSION==18 && !i && (mode&1))resume(b);
            if(mode&2)delivered();
            if(count==14 && i==13 && (mode&1)){
                // WLFW FW_READY preceding the last reply must not count as an ACK.
                b.push({op(9,2),1,40,0,1,1,13,10,0,7,1,0x4000,0x21000004,0});
                b.poll();b.checkTx({op(14,1),1});
                assert(wire.observed().ready==1 && b.c.answers==13 && !wire.complete());
            }
            answer(b,5+i,mode&4);b.checkTx({op(14,1),1});
            if(!(mode&2))delivered();
            if(WPSS_VERSION==18 && !i && !(mode&1))resume(b);
            if(mode&4){
                b.poll();b.states();
                assert(b.s.queuedTx==72 && storage[5]==7 && storage[1]==33);
                b.drain();b.done();
            }
            if((mode&8) && i+1<count){
                b.poll();b.states();assert(!b.s.queuedTx && !b.c.success());
                b.push({op(5,2),1,8320,11});b.poll();
            }
        }
#if WPSS_VERSION == 20
        assert(!b.c.success() && wire.complete());
        for(unsigned wait=0;wait<4;++wait)assert(b.poll()==Action::Wait && !b.c.success());
        if(mode&2){
            b.push({op(9,2),1,40,0,1,1,13,10,0,7,1,0x4000,0x38000004,0});
            b.poll();b.checkTx({op(14,1),1});
            assert(wire.observed().init==1 && !b.c.success());
        }else{
            while(b.c.idleAfterBdf<39)assert(b.poll()==Action::Wait && !b.c.failed);
        }
#endif
        b.poll();
        assert(b.c.success() && wire.complete() && !wire.needed() && wire.accepted()==24278);
        assert(wire.boardBytes()==board.size());
        assert(b.c.wireBytes==(count==14?85528:24664)+72*b.c.txFlow && b.c.txFlow==((mode&4)?count:0u));
    }
    for(unsigned i=0;i<12;++i){
        Fake b;setup(b);auto &w=b.c.fw;
        BoardWire wire(db.data(),db.size(),10);
        switch(i){
        case 0:w.port++;break; case 1:w.chip++;break;case 2:w.fields++;break;
        case 3:w.notices++;break;case 4:w.fwStatus++;break;case 5:w.barHigh++;break;
        case 6:w.cprMv=948;break;case 7:w.cprPresent=false;break;case 8:w.chainPresent=true;break;
        case 9:w.pool={};break;case 10:w.board=1;break;case 11:w.barLow++;break;
        }
        assert(!b.c.attach(wire,storage,sizeof storage) && !b.c.wire);
    }
    for(unsigned i=0;i<4;++i){
        Fake b;setup(b);BoardWire wire(db.data(),db.size(),10);
        assert(b.c.attach(wire,storage,sizeof storage));
        if(i==0)b.skip=b.writes+1;
        b.poll();b.drain();
        if(i==1)answer(b,6,0);
#if WPSS_VERSION >= 19
        if(i==1)assert(b.c.badType==1 && b.c.badMsg==37 && b.c.badTag==2 && b.c.badSize==48);
#endif
        if(i==2)b.done();
        if(i==3){b.push({op(5,2),1,8320,11});b.poll();}
        assert(b.c.failed && !b.c.success() && !wire.accepted());
    }
}

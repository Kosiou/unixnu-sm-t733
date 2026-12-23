#include "IpcrtrFake.h"
#include <cstring>
#include "WlanResources.h"
using Bytes=std::vector<unsigned char>;
static void setup(Fake &b){
    b.open();b.intent();b.sent();b.done();
    b.hello();b.poll();b.checkTx({op(14,1),1});
    assert(b.c.received && !b.c.success());
}
static void announce(Fake &b,unsigned instance=0x301,unsigned node=13,unsigned port=22) {
    b.push({op(9,2),3,52,0,1,4,13,ctrl,0,20,1,ctrl,4,0x45,instance,node,port,0});
    b.poll();
}
static void request(Fake &b,unsigned id,unsigned msg,unsigned length,bool rx=true,unsigned port=22){
    b.states();
    const unsigned off=rx?8:0;
    assert(b.s.queuedTx==off+16+((32+length+7)&~7u));
    auto get=[&](unsigned offset){return b.at(t+((b.at(d)+offset)&mask));};
    if(rx)assert(get(0)==op(14,1));
    assert(get(off)==op(9,1) && get(off+4)==b.c.fw.activeId && get(off+12)==0);
    assert(get(off+16)==1 && get(off+20)==1 && get(off+24)==1 && get(off+28)==0x4000);
    assert(get(off+32)==0 && get(off+36)==length && get(off+40)==13 && get(off+44)==port);
    assert(get(off+48)==((msg<<24)|(id<<8)) && ((get(off+52)>>8)&65535)==length-7);
    b.drain();
}
static Bytes response(unsigned id,unsigned msg) {
    Bytes a{2,(unsigned char)id,0,(unsigned char)msg,0,7,0,2,4,0,0,0,0,0};
    if(id==1)a.insert(a.end(),{16,8,0,1,0,0,0,0,0,0,0});
    if(id==3)a.insert(a.end(),{16,8,0,0x50,0x67,0,0,1,0,0,0,17,4,0,255,0,0,0,18,4,0,7,0,0,0});
    if(id==4)a.insert(a.end(),{16,8,0,0,0,0,16,0,0,0,0,17,4,0,0,0,32,0});
    a[5]=a.size()-7;return a;
}
static void inject(Fake &b,Bytes a,unsigned confirm=0,unsigned port=22){
    unsigned len=a.size();
    b.push({op(9,2),5,32+((len+3)&~3u),0,1,1,13,port,confirm,len,1,0x4000});
    a.resize((len+7)&~7u);
    for(unsigned i=0;i<a.size();i+=8)b.push({Wlfw::get32(&a[i]),Wlfw::get32(&a[i+4])});
    b.poll();
}
int main(){
    {Bytes m(0x20000);
     auto word=[&](unsigned i,unsigned v){for(unsigned j=0;j<4;++j)m[i+j]=v>>(j*8);};
     word(4,0x0c0330db);word(8,4);word(12,3<<16);
     for(unsigned i=0;i<3;++i){
         word(144+24*i,0x62706d73);word(148+24*i,"178"[i]);word(160+24*i,0x40000+16*i);
     }
     WlanResources db{};assert(db.read(m.data(),m.size()) && db.cx==0x40010);
#if WPSS_VERSION >= 13
     assert(db.found==7 && !db.bad && db.groups==1 && db.vrmCount==3 && db.smps==386);
     word(208,0x30020);assert(!db.read(m.data(),m.size()) && db.bad==4 && !db.rf && !db.cx);
     word(196,'9');assert(!db.read(m.data(),m.size()) && db.found==3 && db.smps==642);
     word(196,'8');word(208,0x40020);
     word(8,3);
#if WPSS_VERSION >= 15
     assert(!db.read(m.data(),m.size()) && db.bad==7 && db.vrmCount==0);
#else
     assert(db.read(m.data(),m.size()) && db.found==7 && db.vrmCount==0);
#endif
     word(8,4);
#endif
     word(208,0x40000);assert(!db.read(m.data(),m.size()));
     word(12,0xffff0000);assert(!db.read(m.data(),m.size()));}
    {Wlfw w{};w.sent=3;w.replies=2;auto a=response(3,36);a.erase(a.begin()+25,a.begin()+32);
     a[5]-=7;assert(w.response(a.data(),a.size()) && w.fields==5 && w.board==255);
     w.sent=4;a=response(4,76);a[a.size()-2]=1;assert(!w.response(a.data(),a.size()));}
#if WPSS_VERSION >= 17
    {Wlfw w{};w.port=10;
     for(unsigned id=1;id<30;++id)assert(w.add(2048,id));
     assert(w.add(17408,31) && w.add(8192,30) && w.add(127,32));
     assert(w.freeCount==31 && w.pool.available(6224)==2 && w.pool.choose(6224).bytes==8192);
     unsigned out[18]{};
     assert(w.encode(out,13) && w.activeId==1 && w.freeCount==30 && !w.add(8192,1));
     assert(!w.ack(30,true) && w.ack(1,false) && w.freeCount==30 && w.pool.available(6224)==2);
     assert(w.add(8192,1) && w.pool.available(6224)==3);}
    for(unsigned n=0;n<3;++n){
        Wlfw w{};w.sent=3;w.replies=2;
        auto a=response(3,36);
        a.insert(a.end(),{0x1b,4,0,(unsigned char)n,0,0,0,0x16,4,0,0xcc,3,0,0});
        a[5]+=14;assert(w.response(a.data(),a.size()) && w.chainPresent && w.chains==n &&
            w.cprPresent && w.cprMv==972);
    }
#endif
    // WPSS12 capture: 3 OPEN, 1 OPEN_ACK, 30 remote intents,
    // HELLO and completion, five announcements, one accepted intent request.
    // The interleaving and request sizes below are synthetic.
    {
        Fake b;setup(b);
        for(unsigned j=0;j<29;++j){b.push({op(5,2),1,2048,100+j});b.poll();}
        for(unsigned j=0;j<4;++j){announce(b,1);b.checkTx({op(14,1),3});}
        announce(b,0x301,13,10);request(b,1,32,30,true,10);
        b.push({op(7,2),52});b.poll();
        assert(b.c.packets==42 && b.c.fw.sent==1 && b.c.fw.replies==0 && b.c.fw.adverts==5);
#if WPSS_VERSION == 12
        b.checkTx({op(8,1),1,op(5,1),1,2048,6});
        assert(b.c.tx==296);
        b.push({op(7,2),52});b.poll();
        assert(b.c.failed && b.c.last==7 && b.c.packets==42 && b.c.tx==296);
#else
        b.checkTx({op(8,1),1});
        for(unsigned n:{52u,256u,2048u,1u}){
            b.push({op(7,2),n});b.poll();b.checkTx({op(8,1),1});
        }
        assert(!b.c.failed && b.c.reuseAcks==5 && b.c.maxRequest==2048 && !b.c.notify);
        for(unsigned i=1;i<=4;++i){
            b.push({op(14,2),b.c.fw.activeId});b.poll();inject(b,response(i,Wlfw::message(i-1)),0,10);
            if(i<4)request(b,i+1,Wlfw::message(i),i==1?29:7,true,10);
            else b.checkTx({op(14,1),5});
        }
        b.poll();assert(b.c.success() && b.c.fw.ready() && b.c.tx==536);
#endif
    }
#if WPSS_VERSION >= 13
    for(unsigned n:{0u,2049u,~0u}){
        Fake b;setup(b);b.push({op(7,2),n});b.poll();
        assert(b.c.failed && b.c.requestSize==n && !b.c.reuseAcks);
    }
    {Fake b;setup(b);
     for(unsigned i=0;i<64;++i){b.push({op(7,2),52});b.poll();b.checkTx({op(8,1),1});}
     b.push({op(7,2),52});b.poll();assert(b.c.failed && b.c.reuseAcks==64);}
#endif
    for(unsigned order:{0u,1u}){
        Fake b;setup(b);
        b.c.tail=b.at(d+8)=b.at(d+12)=16368;
        b.c.head=b.c.previous=b.at(d)=b.at(d+4)=16376;
        announce(b,1);b.checkTx({op(14,1),3});assert(!b.c.fw.port);
        announce(b);request(b,1,32,30);
        for(unsigned i=1;i<=4;++i){
            if(!order)b.done();
            inject(b,response(i,Wlfw::message(i-1)));
            if(order){b.checkTx({op(14,1),5});b.done();}
            if(i<4) request(b,i+1,Wlfw::message(i),i==1?29:7,!order);
            else if(!order)b.checkTx({op(14,1),5});
        }
        b.poll();assert(b.c.success() && b.c.fw.chip==0x6750 && b.c.fw.board==255);
        assert(b.c.fw.barSize==0x200000 && b.c.fw.ready() && b.c.tx==472);
    }
    {Fake b;setup(b);announce(b);b.drain();b.done();inject(b,response(1,32),1);
     assert(b.c.fw.resumed==1 && b.c.fw.sent==1);b.drain();b.done();request(b,2,52,29,false);}
    for(unsigned i=0;i<12;++i) {
        Fake b;setup(b);announce(b);b.drain();b.done();
        auto a=response(1,32);
        switch(i){
        case 0:a[1]=2;break;
        case 1:a[3]=36;break;
        case 2:a[0]=1;break;
        case 3:a[5]++;break;
        case 4:a[10]=1;break;
        case 5:a[12]=4;break;
        case 6:a[8]=255;break;
        case 7:a[7]=3;break;
        case 8:a[15]=9;break;
        case 9:a[14]=2;break;
        case 10:a.resize(6);break;
        case 11:a.pop_back();a[5]--;break;
        }
        inject(b,a);assert(b.c.failed && !b.c.success() && !b.c.fw.replies);
    }
    {Fake b;setup(b);announce(b,0x301,12);assert(b.c.failed && !b.c.fw.sent);}
    {Fake b;setup(b);announce(b,0x301,13,0);assert(b.c.failed && !b.c.fw.sent);}
    {Fake b;setup(b);announce(b);b.drain();b.push({op(14,2),3});b.poll();assert(b.c.failed);}
    {Fake b;setup(b);announce(b);b.drain();b.done(6);inject(b,response(1,32));assert(!b.c.fw.ready() && b.c.fw.sent==1);}
    {Wlfw w{};unsigned a[]={0x403,20,0xfffe000d,0xfffe0001,4,0x45,0x301,13,22};
     for(unsigned n=0;n<sizeof(a);++n)assert(!w.receive(a,n,13));
     assert(w.receive(a,sizeof(a),13) && w.port==22);}
}

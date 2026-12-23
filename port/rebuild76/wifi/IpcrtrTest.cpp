#include "IpcrtrFake.h"
int main(){
    for (unsigned ack:{6u,14u}) for(unsigned order=0;order<3;++order){
        Fake b;b.open();
        if(order==0){b.hello();b.got();}
        b.intent();b.sent();
        if(order==1) b.done(ack);
        if(order!=0){b.hello();b.got();}
        if(order!=1)b.done(ack);
        assert(b.poll()==Action::Stop && b.c.success() && b.c.tx==120);
    }
    for(unsigned order:{0u,1u}){
        Fake b;b.open();
        for(int n=0;n<3;++n)b.poll();
        b.checkTx({op(7,1),52});
        if(order)b.intent();
        b.push({op(8,2),1});b.poll();if(!order)b.intent();
        b.sent();b.done();b.hello();b.got();b.poll();assert(b.c.success());
    }
    {Fake b;b.open();b.push({op(7,2),2048});b.poll();
     b.checkTx({op(8,1),1,op(5,1),1,2048,2});b.intent();b.sent();b.done();
     b.hello(2);b.poll();b.checkTx({op(6,1),2});b.poll();assert(b.c.success());}
    {Fake b;b.open();b.intent();b.sent();b.done();
     b.push({op(9,2),1,20,0,0x203,4,0xfffe000d,0xfffe0001,2,0});
     b.got();b.poll();assert(b.c.success() && b.c.peer.version==3);}
    {Fake b;b.open();b.intent();b.sent();b.done();
     b.c.tail=b.at(d+8)=b.at(d+12)=16376;b.c.head=b.c.previous=b.at(d)=b.at(d+4)=16376;
     b.hello();b.got();b.poll();assert(b.c.success() && b.c.head==0 && b.c.tail==64);}
    for(unsigned i=0;i<16;++i){
        Fake b;b.open();b.intent();b.sent();b.hello();
        const auto p=r+b.at(d+8);
        switch(i){
        case 0:b.at(p)=op(9,3);break;
        case 1:b.at(p+4)=2;break;
        case 2:b.at(p+8)=~0u;break;
        case 3:b.at(p+12)=1;break;
        case 4:b.at(p+16)=5;break;
        case 5:b.at(p+20)=1;break;
        case 6:b.at(p+24)=1;break;
        case 7:b.at(p+28)=0;break;
        case 8:b.at(p+36)=~0u;break;
        case 9:b.at(p+40)=17;break;
        case 10:b.at(p+44)=42;break;
        case 11:b.at(p+48)=4;break;
        case 12:b.at(d+4)+=8;break;
        case 13:b.at(d+8)+=1;break;
        case 14:b.s.peer.kernel=1;break;
        case 15:b.s.rx.offset+=8;break;
        }
        unsigned n=b.writes;
        assert(b.poll()==Action::Stop && b.c.failed && !b.c.success() && b.writes==n);
    }
    for(unsigned i=1;i<=8;++i){
        Fake b;b.poll();b.skip=b.writes+i;
        for(unsigned off=16;off<40;off+=4)b.at(t+off)=~0u;
        b.poll();assert(b.c.failed && b.notices==1);
    }
    for(unsigned i=1;i<=40;++i){
        Fake b;b.poll();b.reads=0;b.alter=i;
        b.poll();assert(!b.c.success() && b.notices==1);
    }
    {Fake b;b.open();b.push({op(5,2),65});b.poll();assert(b.c.failed && !b.c.hello);}
    {Fake b;b.open();b.push({op(5,2),1});b.poll();assert(!b.c.hello && !b.c.failed);}
    {Fake b;b.open();b.intent();b.sent();b.hello();b.got();b.poll();assert(!b.c.success());}
    {Fake b;b.open();b.intent();b.sent();b.done();b.poll();assert(!b.c.success());}
}

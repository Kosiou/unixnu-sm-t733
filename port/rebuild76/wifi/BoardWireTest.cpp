#include "BoardWire.h"
#include <cassert>
#include <fstream>
#include <iterator>
#include <vector>
#include <string>
using namespace t733;
using Bytes=std::vector<unsigned char>;
static Bytes load(const std::string &path){
    std::ifstream f(path,std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(f),{});
}
static std::vector<unsigned> packet(bool v3,bool resume,bool confirm,unsigned txn){
    const unsigned n=resume?20:14;
    std::vector<unsigned> p;
    if(v3)p={3u|((resume?7u:1u)<<8)|(unsigned(confirm)<<16),n,(10<<16)|13,0x40000001};
    else p={1,resume?7u:1u,13,10,confirm,n,1,0x4000};
    if(resume)p.insert(p.end(),{7,13,10,0,0});
    else p.insert(p.end(),{2u|(txn<<8)|(0x25u<<24),0x02000700,4,0});
    return p;
}
int main(int argc,char **argv){
    assert(argc==2);
    std::string root=std::string(argv[1])+"/";
    auto db=load(root+"regdb.bin");
    for(unsigned ant:{0u,1u,2u,10u}){
        auto b=load(root+BoardTransfer::filename(255,ant));
        for(unsigned order=0;order<8;++order){
            BoardWire wire(db.data(),db.size(),b.data(),b.size(),255,ant,10);
            unsigned out[BoardSession::maxBytes/4];
            assert(wire.offer(2048,1) && !wire.build(out,sizeof out,16384));
            assert(wire.offer(8192,2));
            for(unsigned j=0;j<14;++j){
                assert(!wire.error() && !wire.complete());
                assert(wire.build(out,sizeof out,16384)>72 && out[1]==2 && out[5]==1);
                bool flow=j%5==0;
                assert(out[8]==flow && !wire.needed());
                auto ack=packet((order&1)!=0,false,true,j+5);
                auto resume=packet((order&1)==0,true,false,0);
                auto receive=[&](auto &v){assert(wire.receive(v.data(),v.size()*4));};
                auto invalid=[&](auto v){
                    for(unsigned i=0;i<v.size()*4;++i){
                        auto wrong=wire;
                        assert(!wrong.receive(v.data(),i) && wrong.error());
                    }
                    const unsigned h=v[0]==1?8:4;
                    const unsigned fields=v[h]==7?h+3:v.size(); // Resume has two unused words.
                    for(unsigned i=0;i<fields;++i){
                        auto wrong=wire;
                        auto bad=v;bad[i]^=~0u;
                        assert(!wrong.receive(bad.data(),bad.size()*4) && wrong.error() && !wrong.needed());
                    }
                };
                invalid(ack);
                if(j==13){
                    auto event=packet(false,false,false,0);
                    event.resize(10);event[5]=7;event[8]=0x38000004;event[9]=0;
                    auto bad=wire;event[9]=0x10000100;
                    assert(!bad.receive(event.data(),40) && !bad.observed().init);
                    event[9]=0;receive(event);
                    assert(wire.observed().init==1 && !wire.observed().ready && !wire.complete());
                }
                if(flow){
                    invalid(resume);
                    if(order&2)receive(resume);
                }
                if(order&4)assert(wire.delivery(2,true));
                receive(ack);
                if(!(order&4))assert(wire.delivery(2,true));
                assert(!wire.complete() && wire.needed()==52);
                assert(!wire.build(out,71,16384) && !wire.build(out,sizeof out,80));
                assert(wire.build(out,72,88)==72);
                unsigned expected[]={0x10009,1,52,0,1,7,1,0x4000,0,20,13,10,7,1,0x4000,0,0,0};
                for(unsigned k=0;k<18;++k)assert(out[k]==expected[k]);
                auto wrong=wire;
                assert(!wrong.delivery(2,true) && wrong.error());
                assert(wire.delivery(1,true));
                if(flow && !(order&2)){assert(!wire.needed());receive(resume);}
            }
            assert(wire.complete() && !wire.needed() && wire.observed().init==1);
            auto event=packet(true,false,true,0);
            event.resize(6);event[1]=7;event[4]=0x21000004;event[5]=0;
            assert(wire.receive(event.data(),24) && wire.observed().ready==1 && !wire.complete());
            assert(wire.build(out,sizeof out,16384)==72 && out[5]==7);
            assert(wire.delivery(1,false) && wire.complete());
        }
    }
}

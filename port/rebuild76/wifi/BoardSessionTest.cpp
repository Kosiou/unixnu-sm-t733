#include "BoardSession.h"
#include "RemoteIntents.h"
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
int main(int argc,char **argv){
    assert(argc==2);
    std::string root=std::string(argv[1])+"/";
    Bytes db=load(root+"regdb.bin");
    {
        glink::RemoteIntents r{};
        assert(!r.add(0,1) && !r.choose(1).bytes && !r.ack(1,true));
        for(unsigned i=0;i<63;++i)assert(r.add(2048,i));
        assert(!r.add(8192,1) && !r.choose(6224).bytes && !r.submit(6224,1));
        assert(r.add(8192,63) && !r.add(8192,64));
        assert(r.choose(6224).id==63 && r.choose(2048).id==0 && !r.choose(0).bytes);
        assert(r.submit(6224,63) && !r.submit(2048,2) && !r.choose(1).bytes);
        assert(!r.ack(1,false) && r.ack(63,false) && !r.ack(63,true));
        assert(!r.choose(6224).bytes && r.add(512,63) && !r.submit(6224,63));
    }
    const unsigned resume[]={7,13,10,0,0};
    for(unsigned ant:{0u,1u,2u,10u}){
        Bytes board=load(root+BoardTransfer::filename(255,ant));
        for(unsigned order=0;order<4;++order){
            BoardSession s(db.data(),db.size(),board.data(),board.size(),255,ant,10);
            Bytes copy[2];
            glink::RemoteIntents intents{};
            for(unsigned i=0;i<30;++i)assert(intents.add(2048,i));
            assert(intents.add(17408,60) && intents.add(8192,61));
            for(unsigned j=0;j<14;++j){
                auto slot=intents.choose(s.needed());
                const unsigned id=slot.id;
                assert(slot.bytes==8192 && id==61);
                unsigned buf[BoardSession::maxBytes/4];
                auto *b=reinterpret_cast<unsigned char *>(buf);
                for(auto &x:buf)x=~0u;
                unsigned n=s.needed();
                assert(n && n<=6224);
                unsigned total=16+((n+7)&~7u);
                assert(!s.build(buf,total-1,16384,n,id));
                assert(!s.build(buf,total,total+8,n,id));
                assert(!s.build(buf,total,16384,n-1,id));
                assert(s.build(buf,total,total+16,slot.bytes,id)==total && !s.needed());
                assert(intents.submit(n,id) && !intents.add(8192,id));
                assert(buf[0]==0x10009 && buf[1]==id && buf[2]==n && !buf[3]);
                assert(buf[4]==1 && buf[5]==1 && buf[6]==1 && buf[7]==0x4000);
                assert(buf[8]==(j%5==0) && buf[10]==13 && buf[11]==10);
                assert(b[48]==0 && b[49]==5+j && b[50]==0 && b[51]==0x25);
                assert(buf[9]>=45 && buf[9]<=6189 && n==32+((buf[9]+3)&~3u));
                unsigned end=48+buf[9];
                for(unsigned k=end;k<total;++k)assert(!b[k]);
                assert(b[end-1]==(j<4?4:1));
                auto &dest=copy[j>=4];dest.insert(dest.end(),b+85,b+end-8);
                unsigned char ack[]={2,(unsigned char)(j+5),0,37,0,7,0,2,4,0,0,0,0,0};
                Bytes r(ack,ack+14);
                if(j%2){
                    r.insert(j%4==1?r.begin()+7:r.end(),{16,8,0,1,2,3,4,5,6,7,8});
                    r[5]=18;
                    auto wrong=s;auto v=r;v[j%4==1?8:15]=7;
                    assert(!wrong.response(v.data(),v.size()) && wrong.error());
                }
                auto mismatch=s;assert(!mismatch.delivery(id+1) && mismatch.error());
                if(buf[8]){
                    auto incorrect=s;unsigned other[]={7,13,11,0,0};
                    assert(!incorrect.resume(other,20) && incorrect.error());
                    if(order&2)assert(s.resume(resume,20));
                }
                if(order&1)assert(intents.ack(id,true) && s.delivery(id));
                assert(!s.needed() && !s.complete());
                assert(s.response(r.data(),r.size()));
                if(!(order&1)){assert(!s.needed() && !s.complete());assert(intents.ack(id,true) && s.delivery(id));}
                if(buf[8] && !(order&2)){assert(!s.needed());assert(s.resume(resume,20));}
                assert(!s.error() && s.complete()==(j==13));
            }
            assert(copy[0]==db && copy[1]==board && !s.needed());
        }
        for(unsigned n:{0u,65535u,~0u}){
            BoardSession bad(db.data(),db.size(),board.data(),board.size(),255,ant,n);
            assert(bad.error() && !bad.needed());
        }
    }
}

#include "Wlfw.h"
#include <cassert>
#include <vector>
using namespace t733::glink;
int main(){
    using Bytes=std::vector<unsigned char>;
    for(unsigned v:{0u,824u,950u,972u,1120u,0xffffffffu}){
        for(unsigned len=0;len<=8;++len){
            for(unsigned times=0;times<3;++times){
                Wlfw w{};
                w.sent=3;w.replies=2;
                Bytes b{2,3,0,0x24,0,0,0,2,4,0,0,0,0,0,16,8,0,0x50,0x67,0,0,1,0,0,0};
                for(unsigned j=0;j<times;++j){
                    b.insert(b.end(),{0x16,(unsigned char)len,0});
                    for(unsigned i=0;i<len;++i)b.push_back(i<4?v>>(8*i):0);
                }
                b[5]=b.size()-7;
                auto bad=w;
                b.insert(b.end(),{2,4,0,0,0,0,0});
                b[5]+=7;
                assert(!bad.response(b.data(),b.size()) && !bad.cprPresent);
                b.resize(b.size()-7);b[5]-=7;
                const bool ok=times==0 || (len==4 && times==1);
                assert(w.response(b.data(),b.size())==ok);
                assert(w.cprPresent==(ok && times) && w.cprMv==(ok && times?v:0));
                assert(w.replies==(ok?3u:2u));
            }
        }
    }
}

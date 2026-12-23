// Reduced WPSS14 capture, only observed resource names, record indexes and addresses.
#include "WlanResources.h"
#include <cassert>
#include <vector>
using t733::WlanResources;
int main(){
    std::vector<uint8_t> db(0x20000);
    auto put=[&](unsigned p,unsigned v){for(unsigned i=0;i<4;++i)db.at(p+i)=v>>(8*i);};
    auto row=[&](unsigned i,unsigned r,unsigned a){
        unsigned e=144+i*24;
        put(e,0x62706d73);put(e+4,r+'0');put(e+16,a);
    };
    put(4,0x0c0330db);put(8,4);put(12,66<<16);
    row(0,1,0x40000);row(1,7,0x40100);row(2,8,0x40200);
    row(16,1,0x40000);row(17,2,0x40400);row(19,7,0x40100);row(20,8,0x40200);
    WlanResources w{};
    auto read=[&](){return w.read(db.data(),db.size());};
#if WPSS_VERSION == 13
    assert(!read() && w.bad==7 && w.found==7 && w.smps==0x186);
#else
    assert(read() && w.repeated==7 && w.found==7 && !w.bad && w.smps==0x186);
    assert(w.xo==0x40000 && w.cx==0x40100 && w.rf==0x40200);
    auto reject=[&](){assert(!read() && !w.xo && !w.cx && !w.rf);};
    for(unsigned i:{1u,19u}){
        for(unsigned a:{0u,0x40101u,0x30100u,0x40104u,0x40000u,0x40200u}){
            row(i,7,a);reject();
        }
        row(i,7,0x40100);assert(read());
    }
    row(19,7,0x40800);row(21,7,0x40100);reject();
    row(19,7,0x40100);assert(read());
    put(8,3);reject();put(8,4);
    row(2,8,0x40100);row(20,8,0x40100);reject();
    row(2,8,0x40200);row(20,8,0x40200);
    put(12,3<<16);assert(read() && !w.repeated);
    put(12,2<<16);reject();
    put(12,0xffff0000);reject();
    put(12,3<<16);assert(read());
    put(4,0);reject();
#endif
}

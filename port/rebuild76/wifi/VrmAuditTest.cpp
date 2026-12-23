#include "VrmAudit.h"
#include "WlanResources.h"
#include <vector>
#include <cassert>
using namespace t733;
int main(){
    std::vector<uint8_t> db(0x20000);
    auto set=[&](unsigned i,unsigned n){for(unsigned b=0;b<4;++b)db.at(i+b)=n>>(b*8);};
    auto row=[&](unsigned i,unsigned rail,unsigned address){
        unsigned p=144+24*i;
        set(p,0x62706d73);set(p+4,rail+'0');set(p+16,address);
    };
    VrmAudit a{};
    WlanResources w{};
    auto read=[&](){return a.read(db.data(),db.size());};
    assert(!read() && !a.read(nullptr,db.size()) && !a.read(db.data(),10));
    set(4,0x0c0330db);set(8,4);set(12,66<<16);
    row(0,1,0x40000);row(3,2,0x40010);row(5,7,0x40020);row(7,8,0x40030);
    assert(read() && a.groups==1 && a.entries==66 && a.count==4 && a.seen==0x186);
    assert(!a.dup && !a.unaligned && !a.alias && !a.typeMismatch && !a.groupMismatch);
    assert(a.rows[2].index==5 && a.rows[2].address==0x40020);
    assert(w.read(db.data(),db.size()) && w.cx==a.rows[2].address);
    for(unsigned mode=0;mode<3;++mode){
        for(unsigned j:{0u,5u,7u}){
            unsigned p=144+j*24;
            set(p+16,0x40000+16*j+(mode==0?1:mode==1?0x10000:0));
            if(mode==2)row(j+10,db[p+4]-'0',0x40800+16*j);
        }
        assert(!w.read(db.data(),db.size()) && w.bad==7 && w.found==7);
        assert(read() && a.seen==0x186 && !a.alias);
        assert(a.unaligned==(mode==0?0x182u:0));
        assert(a.typeMismatch==(mode==1?0x182u:0));
        assert(a.dup==(mode==2?0x182u:0));
    }
    set(8,3);row(3,2,0x40000);
    assert(read() && a.alias==6 && a.groupMismatch==0x186);
    set(12,0xffff0000);assert(!read());
    set(12,17<<16);for(unsigned i=0;i<17;++i)row(i,1,i);
    assert(!read());
}

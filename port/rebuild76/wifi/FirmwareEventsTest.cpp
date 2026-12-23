#include "FirmwareEvents.h"
#include <cassert>
#include <vector>
using namespace t733;
using Bytes=std::vector<unsigned char>;
int main(){
    struct Schema{unsigned char id,sizes[3];};
    const Schema schema[]={{0x21,{}},{0x2b,{4,2}},{0x38,{4,2}},{0x3e,{8}},{0x2c,{4,4,4}}};
    for(auto s:schema){
        for(unsigned mask=0;mask<8;++mask){
            Bytes v{4,0,0,s.id,0,0,0};
            bool valid=true;
            for(unsigned tag=0;tag<3;++tag){
                if(!(mask&(1u<<tag)))continue;
                if(!s.sizes[tag])valid=false;
                v.insert(v.end(),{static_cast<unsigned char>(16+tag),s.sizes[tag],0});
                v.resize(v.size()+s.sizes[tag],0xff);
            }
            v[5]=v.size()-7;FirmwareEvents e{};
            for(unsigned i=0;i<v.size();++i)assert(!e.accept(v.data(),i));
            assert(e.accept(v.data(),v.size())==valid);
            if(!valid)continue;
            assert(e.init==(s.id==0x38) && e.ready==(s.id==0x21) && e.cal==(s.id==0x3e));
            assert(e.pins==(s.id==0x2c) && e.msa==(s.id==0x2b));
            if(mask){
                auto b=v;b.insert(b.end(),v.begin()+7,v.end());b[5]=b.size()-7;
                assert(!e.accept(b.data(),b.size()));
                b=v;b[7]=0;assert(!e.accept(b.data(),b.size()));
                b=v;b[8]++;assert(!e.accept(b.data(),b.size()));
            }
            for(unsigned i=1;i<32;++i)assert(e.accept(v.data(),v.size()));
            assert(!e.accept(v.data(),v.size()));
        }
    }
}

#include "BoardTransfer.h"
#include <cassert>
#include <fstream>
#include <iterator>
#include <vector>
using t733::BoardTransfer;
using Bytes=std::vector<unsigned char>;
int main(int argc,char **argv){
    assert(argc==2);
    assert(!BoardTransfer::filename(0,0) && !BoardTransfer::filename(255,3));
    for(unsigned ant:{0u,1u,2u,10u,99u}){
        const bool db=ant==99;
        std::string name=db?"regdb.bin":BoardTransfer::filename(255,ant);
        std::ifstream f(std::string(argv[1])+"/"+name,std::ios::binary);
        Bytes data{std::istreambuf_iterator<char>(f),{}},reassembled;
        auto type=db?BoardTransfer::File::Regdb:BoardTransfer::File::Board;
        assert(data.size()==(db?24278u:59900u));
        BoardTransfer x(data.data(),data.size(),255,type);
        Bytes b(6189);
        unsigned char ack[]={2,0,0,37,0,7,0,2,4,0,0,0,0,0};
        auto num=[&](int i,unsigned k){unsigned n=0;for(unsigned j=0;j<k;++j)n|=unsigned(b.at(i+j))<<(8*j);return n;};
        for(unsigned seq=0;!x.finished();++seq){
            assert(seq<10);
            unsigned txn=255+seq;
            assert(!x.encode(b.data(),32,txn));
            unsigned n=x.encode(b.data(),b.size(),txn);
            assert(n && n<=6189 && num(1,2)==txn && num(3,2)==37 && num(5,2)==n-7);
            assert(num(7,4)==0x01000101 && num(11,1)==16 && num(14,4)==255);
            assert(num(18,1)==17 && num(21,4)==data.size()-reassembled.size());
            assert(num(25,1)==18 && num(28,4)==seq && num(32,1)==19 && num(33,2)==n-43);
            assert(num(35,2)==n-45 && num(n-8,1)==20 && num(n-4,1)==21 && num(n-1,1)==unsigned(type));
            reassembled.insert(reassembled.end(),b.begin()+37,b.begin()+n-8);
            assert(num(n-5,1)==(reassembled.size()==data.size()));
            assert(!x.encode(b.data(),b.size(),txn+1));
            ack[1]=txn;ack[2]=txn>>8;
            for(auto i:{1,3,5,7,8,10,12}){
                auto invalid=x;ack[i]^=1;assert(!invalid.acknowledge(ack,14));ack[i]^=1;
                assert(invalid.offset==x.offset && !invalid.acknowledge(ack,14));
            }
            assert(x.acknowledge(ack,14));
        }
        assert(data==reassembled && x.seq==(db?4u:10u) && !x.encode(b.data(),b.size(),400));
    }
}

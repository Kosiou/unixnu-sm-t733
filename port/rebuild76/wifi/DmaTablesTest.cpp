#include "DmaTables.h"
#include <cassert>
#include <initializer_list>
using D=t733::DmaTables;
alignas(4096) static uint64_t memory[D::words];
static D::Scratch scratch;
static uint64_t tab(unsigned i){assert(i<24);return 0x102000000ULL+i*8192;}
static uint64_t frame(unsigned i){assert(i<11264);return 0x140000000ULL+((i*7u)%11264u)*4096u;}
int main(){
    assert(!D::build(memory+1,sizeof memory,scratch,tab,frame));
    assert(!D::build(memory,sizeof memory-1,scratch,tab,frame));
    assert(D::build(memory,sizeof memory,scratch,tab,frame));
    assert(D::verify(memory,sizeof memory,tab,frame));
    // Independent walk of the complete 32-bit IOVA space including both guard ranges.
    for(uint64_t a=0;a<0x100000000ULL;a+=4096){
        uint64_t root=memory[a>>30];
        if(!root){assert(a<0x80000000 || a>=0xc0000000);continue;}
        assert(root==(tab(1)|3));
        uint64_t middle=memory[512+((a>>21)&511)];
        if(a<0xa0000000 || a>=0xa2c00000){assert(!middle);continue;}
        unsigned j=(a-0xa0000000)>>12;
        assert(middle==(tab(2+j/512)|3));
        assert(memory[(2+j/512)*512+((a>>12)&511)]==(frame(j)|0x0060000000000e43ULL));
    }
    for(unsigned i=0;i<D::words;i+=157){
        memory[i]^=4;assert(!D::verify(memory,sizeof memory,tab,frame));memory[i]^=4;
    }
    for(uint64_t invalid:{uint64_t(0),uint64_t(0x17a10000),frame(1),tab(1),frame(7)+1,D::limit}){
        assert(!D::build(memory,sizeof memory,scratch,tab,[=](unsigned i){return i==11263?invalid:frame(i);}));
        for(auto v:memory)assert(!v);
    }
    assert(!D::build(memory,sizeof memory,scratch,[](unsigned){return tab(1);},frame));
    for(auto v:memory)assert(!v);
}

// Test both active banks using a memory page protected against writes.
#include "RscSnapshot.h"
#include <cassert>
#include <sys/mman.h>
using namespace t733;
int main() {
    constexpr unsigned bytes=65536;
    auto *r=static_cast<uint32_t *>(mmap(nullptr,bytes,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0));
    assert(r!=MAP_FAILED);
    RscView v{};
    assert(!readRsc(nullptr,bytes,v) && !readRsc(r,bytes-4,v));
    r[3]=(7u<<27)|(2u<<12);
    assert(!readRsc(r,bytes,v));
    r[3]=(8u<<27)|(1u<<12);
    assert(!readRsc(r,bytes,v));
    r[3]=(8u<<27)|(2u<<12);
    r[0xd00/4]=1;
    r[0xd04/4]=2;
    for (unsigned i=0;i<2;++i) {
        auto *b=r+(i?0xfa0:0xd00)/4;
        b[4]=i?7:255;
        b[5]=0x1010000+i;
        b[6]=1-i;
        b[7]=i?7:0;
        b[13]=0x30010; b[14]=i?8:2;
        b[18]=0x30000; b[19]=i?6:2;
        b[48]=i?0:0x300b0; b[49]=i?0:3;
        for(unsigned k=0;k<8;++k) b[15+5*k]=i*16+k;
    }
    assert(mprotect(r,bytes,PROT_READ)==0);
    assert(readRsc(r,bytes,v));
    assert(v.irqEnable==1 && v.irqBefore==2 && v.irqAfter==2);
    for(unsigned i=0;i<2;++i) {
        const auto &s=v.slots[i];
        assert(s.enabled==(i?7:0) && s.wait==(i?7:255));
        assert(s.status==1-i && s.control==0x1010000+i);
        assert(s.addr[0]==0x30010 && s.vote[0]==(i?8:2));
        assert(s.addr[1]==0x30000 && s.vote[1]==(i?6:2));
        assert(s.addr[2]==(i?0:0x300b0) && s.vote[2]==(i?0:3));
        for(unsigned k=0;k<8;++k) assert(s.commands[k]==i*16+k);
    }
    assert(munmap(r,bytes)==0);
}

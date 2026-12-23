// Host-only capacity test for the future WLFW host capability TLV.
// No hardware access. WPSS13 and WPSS14 advertise no DMA ranges.
#include <cassert>
#include <cstdint>
#include <cstring>
#include "Wlfw.h"
#include <cstdio>
int main(){
    using t733::glink::Wlfw;
    Wlfw fw{};
    fw.sent=fw.replies=1;
    fw.port=10;
    assert(fw.add(128,1));
    unsigned words[32]{};
    const unsigned current=fw.encode(words,13);
    assert(current==64 && words[5]==29);
    auto *q=reinterpret_cast<unsigned char *>(words+8);
    assert(q[3]==0x34 && q[22]==0x20);
    // Samsung WLFW: a static array of three little-endian (u64 start,u64 size) pairs.
    const uint64_t ranges[6]={0xa0000000,0x10010000,0x80c00000,0xc00000,0,0};
    static_assert(sizeof(ranges)==48);
    std::memmove(q+22+51,q+22,7);
    q[22]=0x1f;q[23]=48;q[24]=0;
    for(unsigned i=0;i<6;++i)
        for(unsigned j=0;j<8;++j)q[25+i*8+j]=ranges[i]>>(8*j);
    words[5]+=51;q[5]+=51;
    assert(q[73]==0x20 && q[5]==73 && words[5]==80);
    assert(32+words[5]==112 && 16+32+words[5]==128);
    assert(std::fwrite(q+22,1,51,stdout)==51);
}

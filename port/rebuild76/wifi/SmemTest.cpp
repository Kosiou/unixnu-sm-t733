#include "Smem.h"
#include <cassert>
#include <cstring>
#include <vector>
using namespace t733;
namespace {
constexpr unsigned table=kSmemBytes-4096, row=table+32, partition=0x10000, size=0x10000;
std::vector<uint8_t> mem(kSmemBytes,0);
void w16(unsigned off,unsigned value) {
    mem.at(off)=value;
    mem.at(off+1)=value>>8;
}
void w(unsigned off,unsigned value) {
    w16(off,value);
    w16(off+2,value>>16);
}
unsigned low,high;
void init(unsigned hosts=13) {
    mem.assign(kSmemBytes,0);
    w(92,12<<16); w(192,1);
    w(table,0x434f5424); w(table+4,1); w(table+8,1);
    w(row,partition); w(row+4,size); w(row+12,hosts); w(row+16,64);
    w(partition,0x54525024); w(partition+4,hosts); w(partition+8,size);
    low=32; high=size; w(partition+12,low); w(partition+16,high);
}
unsigned add(unsigned id,unsigned bytes,bool cached=false) {
    unsigned len=(bytes+7)&~7u;
    unsigned e=partition+(cached ? high-64 : low);
    unsigned data=cached ? e-len : e+24;
    w16(e,0xa5a5); w16(e+2,id); w(e+4,len);
    w16(e+8,len-bytes); w16(e+10,cached?48:8);
    if(cached) high-=64+len;
    else low+=24+len;
    assert(low<=high);
    w(partition+12,low); w(partition+16,high);
    return data;
}
void peer(unsigned at) {
    w(at,0x504d5324); w(at+4,0x101); w(at+8,13);
    w(at+12,16|(2<<16));
    memcpy(&mem[at+20],"slave-kernel",13); w(at+36,2);
    memcpy(&mem[at+40],"wlan",5);
}
WpssState s;
void expect(SmemResult want) {
    const auto before=mem;
    assert(wpssInspect(mem.data(),mem.size(),s)==want);
    assert(mem==before);
    if(want!=SmemResult::Ok) assert(!s.partition.length && !s.peer.ready());
}
} // namespace
int main() {
    using R=SmemResult;
    assert(wpssInspect(nullptr,kSmemBytes,s)==R::Unmapped);
    assert(wpssInspect(mem.data(),kSmemBytes-1,s)==R::Unmapped);
    init(); expect(R::Ok); assert(!s.queuesPresent() && !s.peer.ready());
    for (unsigned flip=0;flip<2;flip++) {
        init(flip?13:13<<16);
        add(10,8); add(11,64,true);
        unsigned in=add(617,340,flip);
        add(616,340,!flip);
        expect(R::Ok); assert(!s.peer.ready());
        peer(in);
        unsigned d=add(478,32);
        add(479,16384); add(480,4096,true);
        w(d,32); w(d+4,48); w(d+8,4088); w(d+12,16);
        expect(R::Ok);
        assert(s.queuesPresent() && s.peer.ready() && s.inbound.offset==in);
        assert(s.queuedTx==16 && s.queuedRx==24 && s.inbound.length==340);
        w(d+12,4096); expect(R::Ring);
        w(d+12,3); expect(R::Ring);
        w(d+12,0); w(in,0); expect(R::Peer);
        peer(in); add(617,340); expect(R::Item);
    }
    init(); w(192,0); expect(R::Uninitialized);
    init(); w(92,11<<16); expect(R::Version);
    init(); w(table+8,0); expect(R::NoPartition);
    init(); w(table+8,0xffffffff); expect(R::Table);
    init(); w(row+4,0xffffffff); expect(R::Table);
    init(); w(row+16,63); expect(R::Table);
    init(); w(table+8,2); memcpy(&mem[row+48],&mem[row],48); expect(R::Table);
    init(); w(partition+4,1); expect(R::Partition);
    init(); w(partition+12,0xffffffff); expect(R::Partition);
    init(); w(partition+16,8); expect(R::Partition);
    init(); add(478,31); expect(R::Item);
    init(); add(617,339); expect(R::Item);
    init(); add(617,340); w(partition+36,0xffffffff); expect(R::Item);
    init(); add(616,340,true); w(partition+size-64+4,0xffffffff); expect(R::Item);
    init(); add(617,340); w16(partition+40,344); expect(R::Item);
    init(); add(617,340); w16(partition+32,0); expect(R::Item);
    init(); add(617,340); w16(partition+42,0xffff); expect(R::Item);
}

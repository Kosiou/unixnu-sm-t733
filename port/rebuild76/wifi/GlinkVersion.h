// T733 WPSS10. Only VERSION and VERSION_ACK can be emitted. Never acknowledge OPEN.
#pragma once
#include "Smem.h"
namespace t733 {
namespace glink {
constexpr uint32_t size=16384, mask=size-1;
inline void fence() {
#if defined(__aarch64__)
    __asm__ volatile("dsb sy" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}
struct Io {
    volatile uint8_t *p;
    volatile uint32_t *ipcc;
    uint32_t read(uint32_t pos) const {return *reinterpret_cast<volatile uint32_t *>(p+pos);}
    void write(uint32_t pos,uint32_t val) {*reinterpret_cast<volatile uint32_t *>(p+pos)=val;}
    void notify() {*ipcc=24u<<16; fence();}
};
inline bool same(SmemRange a,SmemRange b) {return a.offset==b.offset && a.length==b.length;}
inline bool inside(SmemRange a,SmemRange p) {
    return !(a.offset&3) && a.offset>=p.offset && a.length<=p.length &&
           a.offset-p.offset<=p.length-a.length;
}
inline bool separate(SmemRange a,SmemRange b) {
    return a.offset+a.length<=b.offset || b.offset+b.length<=a.offset;
}
inline bool layout(const WpssState &base,const WpssState &s) {
    const auto p=s.partition;
    return p.offset>=4096 && p.offset<kSmemBytes-4096 && p.length<=kSmemBytes-4096-p.offset &&
        same(p,base.partition) && same(base.descriptor,s.descriptor) && same(base.tx,s.tx) &&
        same(base.outbound,s.outbound) && s.descriptor.length==32 && s.tx.length==size &&
        s.rx.length==size && s.inbound.length==340 && s.outbound.length==340 &&
        inside(s.descriptor,p) && inside(s.tx,p) && inside(s.rx,p) &&
        separate(s.tx,s.rx) && separate(s.descriptor,s.tx) && separate(s.descriptor,s.rx) &&
        separate(s.tx,s.inbound) && separate(s.tx,s.outbound) &&
        separate(s.descriptor,s.inbound) && separate(s.descriptor,s.outbound);
}
enum class Action { Wait, Stop };
struct Probe {
    unsigned sent=0,ack=0,drained=0,opens=0,ipcrtr=0,cid=0,failed=0;
    unsigned command=~0u,version=0,features=0,selected=0,tail=0,head=0,rxBase=0;
    const char *reason="wait";
    bool negotiated() const {return sent && ack && drained && !failed;}
    Action error(const char *why) {reason=why;failed=1;return Action::Stop;}
    template<class Bus> Action poll(Bus &io,const WpssState &base,const WpssState &s) {
        if (failed) return Action::Stop;
        if (!layout(base,s) || !s.peer.ready() || (sent && s.rx.offset!=rxBase)) return error("layout");
        const unsigned d=s.descriptor.offset;
        unsigned txTail=io.read(d),txHead=io.read(d+4),rxTail=io.read(d+8),rxHead=io.read(d+12);
        fence();
        if (((txTail|txHead|rxHead|rxTail)&7) || (txTail|txHead|rxTail|rxHead)>=size)
            return error("index");
        if (((txHead-txTail)&mask)!=s.queuedTx || ((rxHead-rxTail)&mask)!=s.queuedRx)
            return Action::Wait;
        auto stable=[&]() {
            fence();
            return io.read(d)==txTail && io.read(d+4)==txHead && io.read(d+8)==rxTail && io.read(d+12)==rxHead;
        };
        auto rx=[&](unsigned off){return io.read(s.rx.offset+((rxTail+off)&mask));};
        if (!sent) {
            if (txTail!=txHead || txHead || rxTail) return error("baseline");
            if (!s.queuedRx) return Action::Wait;
            const unsigned h=rx(0),f=rx(4);
            fence();
            if (rx(0)!=h || rx(4)!=f || !stable()) return Action::Wait;
            command=h&65535; version=h>>16;
            if (command || version!=1 || s.queuedRx!=8) return error("version");
            features=f;selected=f&1u;
            // The empty, zero-based TX ring has room for both headers plus 16 reserved bytes.
            const unsigned words[4]={0x10000,selected,0x10001,selected};
            for(unsigned i=0;i<4;++i) io.write(s.tx.offset+4*i,words[i]);
            fence();
            for(unsigned i=0;i<4;++i) if(io.read(s.tx.offset+4*i)!=words[i]) return error("staging");
            if(rx(0)!=h || rx(4)!=f || !stable()) return error("changed");
            rxBase=s.rx.offset; tail=8; head=16;
            io.write(d+8,tail); fence();
            if(io.read(d+8)!=tail) return error("tail");
            io.write(d+4,head); fence();
            if(io.read(d+4)!=head) return error("head");
            io.notify(); sent=1; reason="sent";
            return Action::Wait;
        }
        if (txHead!=head || rxTail!=tail || txTail>head || (drained && txTail!=head))
            return error("ownership");
        drained=txTail==head;
        // Peek across OPEN requests without taking ownership of any channel.
        unsigned offset=0,seen=0,channel=0,got=tail==16;
        for(unsigned i=0; i<9 && offset+8<=s.queuedRx; ++i) {
            unsigned h=rx(offset),arg=rx(offset+4),cmd=h&65535;
            fence();
            if (h!=rx(offset) || arg!=rx(offset+4) || !stable()) return Action::Wait;
            if(cmd==1 && !got && (h>>16)==1 && arg==selected) {
                got=1;
                if(!offset) {
                    tail=(tail+8)&mask;
                    io.write(d+8,tail); fence();
                    if (io.read(d+8)!=tail) return error("acktail");
                    ack=1; reason="ack";
                    return Action::Wait;
                }
                offset+=8;
            } else if(cmd==2 && arg && arg<=32 && seen<8) {
                const unsigned total=8+((arg+7)&~7u);
                if(total>s.queuedRx-offset) return Action::Wait;
                if(arg==7) {
                    unsigned a=rx(offset+8),b=rx(offset+12);
                    fence();
                    if(a!=rx(offset+8) || b!=rx(offset+12) || !stable()) return Action::Wait;
                    if(a==0x52435049 && (b&0xffffff)==0x005254) channel=h>>16;
                }
                ++seen; offset+=total;
            } else return error("unexpected");
        }
        if (!stable()) return Action::Wait;
        if (channel) {ipcrtr=1;cid=channel;}
        if(ack && !got) return error("lostack");
        opens=seen;ack=got;
        if(negotiated()) {
            reason=ipcrtr?"ipcrtr":"negotiated";
            if(ipcrtr) return Action::Stop;
        }
        return Action::Wait;
    }
};
}
}

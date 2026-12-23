// One fixed IPCRTR endpoint. WPSS11 ends at HELLO, WPSS12 adds the WLFW control client.
// Wire layout from the T733 kernel drivers/rpmsg/qcom_glink_native.c and net/qrtr/qrtr.c.
#pragma once
#include "GlinkVersion.h"
#if WPSS_VERSION >= 12
#include "Wlfw.h"
#if WPSS_VERSION >= 18
#include "BoardWire.h"
#endif
#endif
#ifdef T733_ATH_QUERIES
#if WPSS_VERSION != 17
#error "Requires reusable GLINK intents without the fixed BoardWire client"
#endif
#include "AthWire.h"
#endif
namespace t733 {
namespace glink {
constexpr unsigned ctrl=0xfffffffeu, local=1, messageBytes=52;
inline unsigned op(unsigned cmd,unsigned cid) {return cmd|(cid<<16);}
struct Hello {
    unsigned version=0,node=0;
    bool parse(const unsigned *p,unsigned len) {
        if (len<20 || len>2048 || len%4) return false;
        unsigned src=0,dst=0,n=0,h=0,v=p[0]&255;
        if(v==1 && len>=36 && p[0]==1 && p[1]==2 && p[4]<=1 &&
           (p[3]==ctrl || p[3]==65535) && (p[7]==ctrl || p[7]==65535)) {
            src=p[2];dst=p[6];n=p[5];h=32;
        } else if (v==3 && ((p[0]>>8)&255)==2 && !(p[0]&0xfe0000) &&
                   (p[2]>>16)>=65534 && (p[3]>>16)>=65534) {
            src=p[2]&65535;dst=p[3]&65535;n=p[1];h=16+(p[0]>>24);
            if (h%4 || src==65535) return false;
            if (dst==65535) dst=~0u;
        } else return false;
        if (src==~0u || src==local || (dst!=local && dst!=~0u) ||
            n<4 || n>2048 || h+((n+3)&~3u)!=len || p[h/4]!=2) return false;
        node=src;version=v;return true;
    }
};
#ifdef T733_ATH_QUERIES
struct QueryChannel {
#else
struct Channel {
#endif
    // One receive intent, held in the worker object, with no fragmented messages.
    unsigned frame[516]{};
    unsigned tail=0,head=0,remote=0,rx=0,tx=0,previous=0;
    unsigned riidSize=0,opened=0,offered=0,available=0,riid=0,requested=0,requestAck=0;
    unsigned hello=0,received=0,complete=0,drained=0,failed=0,skipped=0;
    unsigned last=0,packets=0,wait=0,notify=0,acks=0;
#if WPSS_VERSION >= 13
    unsigned reuseAcks=0,requestSize=0,maxRequest=0;
#endif
#ifdef T733_ATH_QUERIES
    AthWire queries{};
#endif
    Hello peer{};
    const char *reason="idle";
#if WPSS_VERSION >= 12
    Wlfw fw{};
#endif
#if WPSS_VERSION >= 18
    BoardWire *wire=nullptr;
    unsigned *scratch=nullptr;
    unsigned segments=0,deliveries=0,answers=0,rxFlow=0,txFlow=0,wireBytes=0;
    unsigned large=0,smallest=0;
#if WPSS_VERSION == 20
    unsigned idleAfterBdf=0;
    bool observedEnd=false;
#endif
#if WPSS_VERSION >= 19
    // Only protocol metadata, no addresses, identifiers or message bodies.
    unsigned badType=0,badSize=0,badTag=0,badMsg=0,badResult=0,badCode=0;
    void explain(const unsigned *p,unsigned len,unsigned type){
        badType=type;badSize=len;
        const unsigned h=p[0]==1?32u:16u+(p[0]>>24);
        if(type!=1 || h>len || len-h<7 || (h&3))return;
        auto *q=reinterpret_cast<const unsigned char *>(p)+h;
        badTag=q[0];badMsg=Wlfw::get16(q+3);
        if(len-h>=14 && badTag==2 && badMsg==0x25 && q[7]==2 && Wlfw::get16(q+8)==4){
            badResult=Wlfw::get16(q+10);badCode=Wlfw::get16(q+12);
        }
    }
#endif
    bool attach(BoardWire &next,unsigned *storage,unsigned capacity) {
        if(wire || failed || !storage || capacity<BoardSession::maxBytes || !fw.ready() ||
           fw.port!=10 || fw.chip!=1 || fw.board!=255 || fw.fields!=5 || fw.notices || fw.fwStatus ||
           fw.barHigh || fw.barLow!=0x61e00000 || fw.barSize!=0x200000 ||
           !fw.cprPresent || fw.cprMv!=949 || fw.chainPresent || fw.resumed ||
           peer.node!=13 || !complete || !received || next.needed()!=6224)return false;
        large=fw.pool.available(6224);
        smallest=fw.pool.choose(6224).bytes;
        if(!large || !next.take(fw.pool))return false;
        scratch=storage;wire=&next;
        return true;
    }
#endif
    bool success() const {
#if WPSS_VERSION >= 18
        if(!wire || !wire->complete() || wire->accepted()!=24278 ||
           segments!=(WPSS_VERSION==20?14u:4u) || answers!=segments ||
           deliveries!=segments+txFlow || rxFlow!=(WPSS_VERSION>=19?0u:1u))return false;
#if WPSS_VERSION == 20
        if(!observedEnd || wire->boardBytes()!=59900 || wireBytes!=85528+72*txFlow)return false;
#endif
#endif
#if WPSS_VERSION >= 12
#ifdef T733_ATH_QUERIES
        if(!queries.ready())return false;
#else
        if(!fw.ready())return false;
#endif
#endif
        return opened && offered && available && hello && received &&
                                 complete && drained && !failed;}
    Action error(const char *name) {failed=1;reason=name;return Action::Stop;}
    template<class Bus> Action poll(Bus &io,const WpssState &base,const WpssState &s,const Probe &g) {
#ifdef T733_ATH_QUERIES
        // A serving client needs a fresh stable descriptor even after mode OFF.
        if (failed || (!queries.driver && success())) return Action::Stop;
#else
        if (failed || success()) return Action::Stop;
#endif
        if (!g.negotiated() || !g.ipcrtr || !g.cid || !g.selected || g.head!=16 ||
            (g.tail!=8 && g.tail!=16) || !layout(base,s) || !s.peer.ready() || s.rx.offset!=g.rxBase)
            return error("layout");
        if (!remote) {head=g.head;previous=head;tail=g.tail;remote=g.cid;reason="open";}
        if (g.cid!=remote || packets>=(WPSS_VERSION>=13?192u:96u)) return error("limit");
        const unsigned d=s.descriptor.offset;
        const unsigned t=io.read(d),h=io.read(d+4),u=io.read(d+8),v=io.read(d+12);
        fence();
        if ((t|h|u|v)>=size || ((t|h|u|v)&7) || h!=head || u!=tail ||
            ((t-previous)&mask)>((head-previous)&mask)) return error("owner");
        const unsigned queued=(v-u)&mask;
        if (s.queuedRx!=queued || s.queuedTx!=((h-t)&mask)) return Action::Wait;
        auto stable=[&](){fence();return io.read(d)==t && io.read(d+4)==h &&
                                         io.read(d+8)==u && io.read(d+12)==v;};
        auto word=[&](unsigned i){return io.read(s.rx.offset+((u+i*4)&mask));};
        auto matches=[&](unsigned count){
            fence();
            for(unsigned i=0;i<count;++i) if(frame[i]!=word(i)) return false;
            return stable();
        };
        if (!stable()) return Action::Wait;
        previous=t;drained=t==head;
#ifdef T733_ATH_QUERIES
        if(queries.driver && queued)drained=0;
#endif
#if WPSS_VERSION == 20
        // Process queued frames before completing. At most 40 idle polls inside
        // the original 200-sample budget. No new command or change of radio mode.
        if(wire && wire->complete() && drained && !queued){
            observedEnd=wire->observed().init || ++idleAfterBdf>=40;
        }
#endif
        if (success()) {reason="ok";return Action::Stop;}
        unsigned small[48]{},count=0,bytes=0;
        unsigned *out=small;
        unsigned limit=48;
#ifdef T733_ATH_QUERIES
        bool dispatch=false;
#endif
        bool kick=false;
        auto put=[&](unsigned a,unsigned b){out[count++]=a;out[count++]=b;};
        if (queued) {
            frame[0]=word(0);frame[1]=word(1);
            if(!matches(2)) return Action::Wait;
            const unsigned cmd=frame[0]&65535,cid=frame[0]>>16,arg=frame[1];
            last=cmd;bytes=8;
            if(cmd==2) {
                if(!arg || arg>32) return error("name");
                bytes+=((arg+7)&~7u);
            } else if(cmd==5) {
                if(!arg || arg>64) return error("count");
                bytes+=arg*8;
            } else if(cmd==9) {
                if(queued<16) return Action::Wait;
                frame[2]=word(2);frame[3]=word(3);
                if(!matches(4)) return Action::Wait;
                if(!frame[2] || frame[2]>2048 || frame[3]) return error("chunk");
                bytes=16+((frame[2]+7)&~7u);
            }
            if(queued<bytes) return Action::Wait;
            for(unsigned i=cmd==9?4:2;i<bytes/4;++i) frame[i]=word(i);
            if(!matches(bytes/4)) return Action::Wait;
            if(cmd==2) {
                if (!cid || ((frame[2+(arg-1)/4]>>(((arg-1)%4)*8))&255)) return error("string");
                if (cid==remote) {
                    if (rx || arg!=7 || frame[2]!=0x52435049 || (frame[3]&0xffffff)!=0x5254)
                        return error("identity");
                    put(op(4,remote),0);put(op(2,local),7);put(0x52435049,0x5254);
                    rx=1;reason="opening";
                } else if(++skipped>7) return error("opens");
            } else if(cmd==1 && g.tail==8 && !acks && cid==1 && arg==g.selected) {
                ++acks;
            } else if(cmd==4 && cid==local && !arg && rx && !opened) {
                opened=1;reason="intent";
#if WPSS_VERSION >= 12
                put(op(5,local),5);
                for(unsigned i=1;i<=5;++i)put(2048,i);
#else
                put(op(5,local),1);put(2048,1);
#endif
                offered=1;
            } else if(cmd==13 && !cid && !arg) {
                kick=true;
            } else if(cid!=remote || !rx) return error("cid");
            else if(cmd==5) {
                for(unsigned i=0;i<arg;++i) {
                    const unsigned len=frame[2+i*2],id=frame[3+i*2];
                    if (!len) return error("intent");
                    if(!available && len>=messageBytes) {available=1;riid=id;riidSize=len;}
#if WPSS_VERSION >= 12
#if WPSS_VERSION >= 18
                    else if(wire){if(!wire->offer(len,id))return error("offer");}
#endif
                    else if((available && !complete && id==riid) || !fw.add(len,id))return error("duplicate");
#endif
                }
            }
#if WPSS_VERSION >= 13
            else if(cmd==7) {
                // qcom_glink_handle_intent_req: acknowledge each request when a
                // suitable reusable local intent is already advertised.
                requestSize=arg;
                if(arg>maxRequest)maxRequest=arg;
                if(!opened || !offered || !arg || arg>2048)return error("intent_size");
                if(reuseAcks>=64)return error("intent_limit");
                put(op(8,local),1);++reuseAcks;
#elif WPSS_VERSION == 12
            else if(cmd==7 && arg && arg<=2048 && !notify) {
                put(op(8,local),1);put(op(5,local),1);put(2048,6);notify=1;
#else
            else if(cmd==7 && arg && arg<=2048 && !notify && !received) {
                // Separate requested intent. The base intent remains valid after OPEN_ACK.
                put(op(8,local),1);put(op(5,local),1);put(2048,2);notify=1;
#endif
            } else if(cmd==8 && requested && !requestAck && arg==1) {
                requestAck=1;
            } else if(cmd==15) {
                // Modem control signal update, no reply.
            } else if((cmd==6 || cmd==14) && hello && !complete && arg==riid) {
                complete=1;
#if WPSS_VERSION >= 12
                if(cmd==14 && !fw.add(riidSize,riid))return error("reuse");
            } else if((cmd==6 || cmd==14) && complete) {
#if WPSS_VERSION >= 18
                if(wire){
                    if(!wire->delivery(arg,cmd==14))return error("regack");
                    ++deliveries;
                }else
#endif
#ifdef T733_ATH_QUERIES
                if(!queries.ack(fw.pool,arg,cmd==14))return error("ack");
#else
                if(!fw.ack(arg,cmd==14))return error("ack");
#endif
            } else if(cmd==9 && opened && offered && arg && arg<=5+notify) {
                if(!received) {
                    if(!peer.parse(frame+4,frame[2]) || peer.node!=13)return error("qrtr");
                    received=1;
                }
#if WPSS_VERSION >= 18
                else if(wire){
                    const unsigned type=frame[4]==1?frame[5]:(frame[4]>>8)&255;
                    if(type==1 || type==7){
                        if(!wire->receive(frame+4,frame[2])){
#if WPSS_VERSION >= 19
                            explain(frame+4,frame[2],type);
#endif
                            return error("regreply");
                        }
                        if(type==7)++rxFlow;
                        else if(wire->segments()==answers+1)++answers;
#if WPSS_VERSION == 20
                        // BoardWire accepts only a checked WLFW event or a matching response.
                        else if(wire->segments()!=answers)return error("unexpected_event");
#else
                        else return error("unexpected_event");
#endif
                    }else if(!fw.receive(frame+4,frame[2],peer.node))return error("service");
                }
#endif
#ifdef T733_ATH_QUERIES
                else dispatch=true;
#else
                else if(!fw.receive(frame+4,frame[2],peer.node))return error("wlfw");
#endif
                put(op(14,local),arg);
#else
            } else if(cmd==9 && opened && offered && (arg==1 || (arg==2 && notify))) {
                if (received) {
                    // Leave subsequent data in the FIFO rather than delivering it.
                    if (complete) return Action::Wait;
                    return error("extra");
                }
                if (!peer.parse(frame+4,frame[2])) return error("qrtr");
                put(op(6,local),arg);received=1;
#endif
            } else return error("command");
        }
        if(opened && available && !hello && (!requested || requestAck)) {
            // Header v1, control ports, 20-byte zero-filled HELLO, padded to 8 bytes.
            put(op(9,local),riid);put(messageBytes,0);
            put(1,2);put(local,ctrl);put(0,20);put(~0u,ctrl);put(2,0);put(0,0);put(0,0);
            hello=1;reason="hello";
        } else if(!queued && opened && !available && !requested && ++wait>=3) {
            put(op(7,local),messageBytes);requested=1;reason="request";
        }
#ifdef T733_ATH_QUERIES
        if(received && complete && !count && !queued && !s.queuedTx &&
           !queries.build(fw,out,limit,count))return error("query");
#elif WPSS_VERSION >= 12
        if(received && complete && count<=24 && !fw.ready()) {
            unsigned n=fw.encode(out+count+4,peer.node);
            if(n){
                put(op(9,local),fw.activeId);put(n,0);
                count+=((n+7)&~7u)/4;
                reason="qmi";
            } else if(!fw.port)reason="service";
        }
#endif
#if WPSS_VERSION >= 18
        // Publish large frames on an empty turn, after all queued ACKs.
        if(wire && !count && !queued && !s.queuedTx && wire->needed()){
            const unsigned n=wire->build(scratch,BoardSession::maxBytes,size);
            if(wire->error())return error("regbuild");
            if(n){
                if(n>BoardSession::maxBytes || n%8)return error("regsize");
                if(scratch[5]==7)++txFlow;
                else ++segments;
                wireBytes+=n;out=scratch;limit=BoardSession::maxBytes/4;count=n/4;
                reason="regdb";
            }
        }
#endif
        if(!count && !bytes) return Action::Wait;
        if(count>limit || count*4+16>size-s.queuedTx || !matches(bytes/4)) return error("changed");
        for(unsigned i=0;i<count;++i) io.write(s.tx.offset+((head+4*i)&mask),out[i]);
        fence();
        for(unsigned i=0;i<count;++i)
            if(io.read(s.tx.offset+((head+4*i)&mask))!=out[i]) return error("staging");
        if(!matches(bytes/4)) return error("stale");
        if(bytes) {
            tail=(tail+bytes)&mask;io.write(d+8,tail);fence();
            if(io.read(d+8)!=tail) return error("tail");
            ++packets;
        }
        if(count) {
            head=(head+count*4)&mask;io.write(d+4,head);fence();
            if(io.read(d+4)!=head) return error("head");
            drained=0;tx+=count*4;
        }
        if(count || kick) io.notify();
#ifdef T733_ATH_QUERIES
        if(dispatch && !queries.receive(fw,frame+4,frame[2]))return error("reply");
#endif
        if(success()) {reason="ok";return Action::Stop;}
        return Action::Wait;
    }
};
}
}

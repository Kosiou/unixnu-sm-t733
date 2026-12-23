// QRTR framing for the post-0x4c WLFW session. The caller owns TX storage.
// Flow control follows net/qrtr/qrtr.c in the T733 kernel.
#pragma once
#include "BoardSession.h"
#include "RemoteIntents.h"
#include "FirmwareEvents.h"
namespace t733 {
class BoardWire {
    using Byte=BoardSession::Byte;
    enum class Kind {None,Segment,Resume};
    BoardSession session;
    FirmwareEvents events{};
    glink::RemoteIntents intents{};
    Kind active=Kind::None;
    unsigned port;
    bool pendingResume=false,failed=false;
    bool reject(){failed=true;return false;}
public:
    BoardWire(const Byte *db,unsigned dbBytes,const Byte *bdf,unsigned bdfBytes,
              unsigned board,unsigned antenna,unsigned remote):
        session(db,dbBytes,bdf,bdfBytes,board,antenna,remote),port(remote){}
    BoardWire(const Byte *db,unsigned dbBytes,unsigned remote):
        session(db,dbBytes,remote),port(remote){}
    unsigned accepted()const{return session.accepted();}
    unsigned boardBytes()const{return session.boardBytes();}
    unsigned segments()const{return session.segments();}
    bool take(glink::RemoteIntents &pool){
        if(error() || active!=Kind::None || intents.available(1) || !pool.choose(6224).bytes)return reject();
        intents=pool;
        pool={};
        return true;
    }
    const FirmwareEvents &observed()const{return events;}
    bool error()const{return failed || session.error();}
    bool complete()const{return !error() && active==Kind::None && !pendingResume && session.complete();}
    bool offer(unsigned capacity,unsigned id){
        if(error() || !intents.add(capacity,id))return reject();
        return true;
    }
    unsigned needed()const{
        if(error() || active!=Kind::None)return 0;
        return pendingResume?52:session.needed();
    }
    unsigned build(unsigned *p,unsigned capacity,unsigned freeBytes){
        const unsigned bytes=needed();
        if(!p || !bytes || freeBytes>16384 || (freeBytes&7))return 0;
        auto slot=intents.choose(bytes);
        if(!slot.bytes)return 0;
        unsigned n;
        if(pendingResume){
            // GLINK header 16, QRTR v1 header 32, control payload 20, alignment 4.
            if(capacity<72 || freeBytes<88)return 0;
            p[0]=0x10009;p[1]=slot.id;p[2]=52;p[3]=0;
            p[4]=1;p[5]=7;p[6]=1;p[7]=0x4000;p[8]=0;p[9]=20;p[10]=13;p[11]=port;
            p[12]=7;p[13]=1;p[14]=0x4000;p[15]=p[16]=p[17]=0;
            n=72;pendingResume=false;active=Kind::Resume;
        }else{
            n=session.build(p,capacity,freeBytes,slot.bytes,slot.id);
            if(!n)return 0;
            active=Kind::Segment;
        }
        if(!intents.submit(bytes,slot.id)){reject();return 0;}
        return n;
    }
    bool delivery(unsigned id,bool reuse){
        if(error() || active==Kind::None || !intents.ack(id,reuse))return reject();
        if(active==Kind::Segment && !session.delivery(id))return reject();
        active=Kind::None;
        return true;
    }
    // QRTR service announcements are routed separately from WLFW indications.
    bool receive(const unsigned *p,unsigned len){
        if(error() || !p || len<20 || len>2048 || len%4)return reject();
        unsigned header,type,confirm,n;
        if(p[0]==1 && len>=36){
            if(p[2]!=13 || p[3]!=port || p[6]!=1 || p[7]!=0x4000)return reject();
            header=32;type=p[1];confirm=p[4];n=p[5];
        }else if((p[0]&255)==3){
            if(port>65535 || p[2]!=((port<<16)|13) || p[3]!=0x40000001)return reject();
            header=16+(p[0]>>24);type=(p[0]>>8)&255;confirm=(p[0]>>16)&255;n=p[1];
        }else return reject();
        if((header&3) || !n || n>2048 || header+((n+3)&~3u)!=len || confirm>1)return reject();
        const unsigned *body=p+header/4;
        if(type==7){
            if(confirm || !session.resume(body,n))return reject();
            return true;
        }
        if(type!=1 || (confirm && pendingResume))return reject();
        auto *q=reinterpret_cast<const Byte *>(body);
        if(q[0]==4){
            if(!events.accept(q,n))return reject();
        }else if(!session.response(q,n))return reject();
        pendingResume|=confirm!=0;
        return true;
    }
};
}

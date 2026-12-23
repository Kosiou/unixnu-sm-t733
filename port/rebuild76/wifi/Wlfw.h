// WCN6750 control client. Wire constants from icnss2/qmi.c and
// cnss_utils/wlan_firmware_service_v01.{h,c} in the Samsung SM7325 tree.
// A firmware-reported address is metadata only. Never map or dereference it here.
#pragma once
#if WPSS_VERSION >= 17
#include "RemoteIntents.h"
#endif
namespace t733 {
namespace glink {
struct Wlfw {
    using Byte=unsigned char;
    static constexpr unsigned client=0x4000,instance=0x301,service=0x45;
    unsigned adverts=0,seen=0,instanceSeen=0,port=0,sent=0,replies=0,acks=0;
    unsigned lastMsg=0,err=0,notices=0,fwStatus=0,chip=0,board=255,soc=0,fields=0;
    // Like icnss2, default board to 255 if TLV 17 is absent. fields bit 1 distinguishes both cases.
    unsigned barLow=0,barHigh=0,barSize=0,barPresent=0,resume=0,resumed=0,rx=0,lastType=0;
#if WPSS_VERSION >= 17
    // Samsung wlfw_cap_resp_msg_v01 TLV 0x16. Metadata only. Never write a TCS from this.
    unsigned cprMv=0;
    bool cprPresent=false,chainPresent=false;
    unsigned chains=0;
    RemoteIntents pool{};
#endif
    unsigned ids[8]{},freeCount=0,busy=0,activeId=0;
    static unsigned get16(const Byte *p){return p[0]|(unsigned(p[1])<<8);}
    static unsigned get32(const Byte *p){return get16(p)|(get16(p+2)<<16);}
    static unsigned message(unsigned i) {
        switch(i){case 0:return 0x20;case 1:return 0x34;case 2:return 0x24;case 3:return 0x4c;}
        return 0;
    }
    bool ready() const {
        return port && replies==4 && acks==sent+resumed && !busy && !resume &&
               (fields&1) && barPresent && barSize>=0x200000 && !err;
    }
    bool add(unsigned n,unsigned id) {
#if WPSS_VERSION >= 17
        if(!pool.add(n,id))return false;
        freeCount=pool.available(128);
        return true;
#else
        if(n<128) return true;
        if(busy && activeId==id) return false;
        for(unsigned i=0;i<freeCount;++i) if(ids[i]==id) return false;
        if(freeCount<8) ids[freeCount++]=id;
        return true;
#endif
    }
    bool ack(unsigned id,bool reuse) {
        if(!busy || id!=activeId) return false;
#if WPSS_VERSION >= 17
        if(!pool.ack(id,reuse))return false;
        freeCount=pool.available(128);
#else
        if(reuse && freeCount<8) ids[freeCount++]=id;
#endif
        ++acks;busy=0;
        return true;
    }
    // One request in flight. Confirmed GLINK delivery and QMI result are independent.
    unsigned encode(unsigned *p,unsigned node) {
        if(!port || busy || !freeCount || (!resume && (sent>=4 || sent!=replies))) return 0;
#if WPSS_VERSION >= 17
        const auto slot=pool.choose(128);
        if(!slot.bytes || !pool.submit(128,slot.id))return 0;
        busy=1;activeId=slot.id;freeCount=pool.available(128);
#else
        busy=1;activeId=ids[--freeCount];
#endif
        p[0]=1;p[1]=resume?7:1;p[2]=1;p[3]=client;p[4]=0;p[6]=node;p[7]=port;
        if(resume){
            resume=0;++resumed;p[5]=20;p[8]=7;p[9]=1;p[10]=client;p[11]=p[12]=0;
            return 52;
        }
        // Only the fixed requests below are supported. Zero all padding on the wire.
        for(unsigned i=8;i<18;++i)p[i]=0;
        auto *q=reinterpret_cast<Byte *>(p+8);
        unsigned n=7;
        auto tlv=[&](unsigned type,unsigned size,unsigned value){
            q[n++]=Byte(type);q[n++]=Byte(size);q[n++]=0;
            for(unsigned i=0;i<size;++i)q[n++]=Byte(value>>(8*i));
        };
        lastMsg=message(sent);
        if(!sent){
            tlv(0x10,1,1);tlv(0x14,1,1);tlv(0x15,4,0x4b4e454c);
            tlv(0x18,1,1);tlv(0x1b,1,1);
        } else if(sent==1){
            // One client. No DMA ranges, tracing, or calibration-complete claim.
            tlv(0x10,4,1);tlv(0x14,1,1);tlv(0x1a,1,0);tlv(0x20,4,2);
        }
        q[1]=Byte(++sent);q[3]=Byte(lastMsg);q[5]=Byte(n-7);p[5]=n;
        return 32+((n+3)&~3u);
    }
    bool response(const Byte *q,unsigned n) {
        if(n<7 || get16(q+5)!=n-7) return false;
        const unsigned id=get16(q+3);
        if(q[0]==4) {
            if(id!=0x21 && id!=0x38 && id!=0x3e && id!=0x2c) return false;
            ++notices;return true;
        }
        if(q[0]!=2 || replies>=4 || sent!=replies+1 || get16(q+1)!=sent ||
           id!=message(replies)) return false;
#if WPSS_VERSION >= 17
        unsigned reportedMv=0,reportedChains=0;
#endif
        unsigned present=0;
        for(unsigned i=7;i<n;){
            if(n-i<3)return false;
            const unsigned tag=q[i],len=get16(q+i+1);
            i+=3;
            if(len>n-i)return false;
            const Byte *v=q+i;
            if(tag<32) {
                if(present&(1u<<tag))return false;
                present|=1u<<tag;
            }
            if(tag==2) {
                if(len!=4)return false;
                err=get16(v+2);
                if(get16(v) || err)return false;
            } else if(id==0x20 && tag==16){
                if(len!=8)return false;
                fwStatus=get32(v);
            } else if(id==0x24 && tag>=16 && tag<=18) {
                if(len!=(tag==16?8u:4u))return false;
                if(tag==16)chip=get32(v);
                if(tag==17)board=get32(v);
                if(tag==18)soc=get32(v);
                fields|=1u<<(tag-16);
#if WPSS_VERSION >= 17
            } else if(id==0x24 && tag==0x16){
                if(len!=4)return false;
                reportedMv=get32(v);
            } else if(id==0x24 && tag==0x1b){
                if(len!=4)return false;
                reportedChains=get32(v);
#endif
            } else if(id==0x4c && tag==16){
                if(len!=8)return false;
                barLow=get32(v);barHigh=get32(v+4);barPresent=!!(barLow|barHigh);
            } else if(id==0x4c && tag==17){
                if(len!=4)return false;
                barSize=get32(v);
            }
            i+=len;
        }
        if(!(present&4) || (id==0x24 && !(fields&1)) ||
           (id==0x4c && (!barPresent || barSize<0x200000))) return false;
#if WPSS_VERSION >= 17
        if(id==0x24){
            cprPresent=(present&(1u<<0x16))!=0;
            cprMv=reportedMv;
            chainPresent=(present&(1u<<0x1b))!=0;
            chains=reportedChains;
        }
#endif
        ++replies;return true;
    }
    bool receive(const unsigned *p,unsigned len,unsigned peer) {
        if(len<20 || len>2048 || (len&3))return false;
        unsigned h,n,type,src,dst,sp,dp,confirm;
        if(p[0]==1 && len>=36) {
            h=32;type=p[1];src=p[2];sp=p[3];confirm=p[4];n=p[5];dst=p[6];dp=p[7];
        } else if((p[0]&255)==3) {
            h=16+(p[0]>>24);type=(p[0]>>8)&255;confirm=(p[0]>>16)&255;
            n=p[1];src=p[2]&65535;sp=p[2]>>16;dst=p[3]&65535;dp=p[3]>>16;
            if(dst==65535)dst=~0u;
        } else return false;
        if(h%4 || !n || n>2048 || h+((n+3)&~3u)!=len || confirm>1 ||
           src!=peer || (dst!=1 && dst!=~0u))return false;
        const unsigned *v=p+h/4;
        ++rx;lastType=type;
        if(type==1 && dp==client && dst==1 && port && sp==port) {
            if(confirm && resume)return false;
            if(!response(reinterpret_cast<const Byte *>(v),n))return false;
            resume|=confirm;return true;
        }
        if((dp!=0xfffffffe && dp!=65535 && dp!=65534) || confirm || n<4 || v[0]!=type)return false;
        if(type==2 || type==9 || type==6)return true;
        if((type!=4 && type!=5) || n!=20)return false;
        if(type==4)++adverts;
        if(v[1]!=service)return true;
        ++seen;if(!port)instanceSeen=v[2];
        if(v[2]!=instance)return true;
        if(type!=4 || v[3]!=peer || !v[4] || v[4]>=0xfffffffeu || v[4]==65535 || (port && v[4]!=port))return false;
        port=v[4];return true;
    }
};
}
}

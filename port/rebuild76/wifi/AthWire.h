// Optional alternative to the fixed WPSS17 client, using the same GLINK
// channel. Query-only by default. An explicitly bound session drives ath11k.
#pragma once
#include "AthTransport.h"
#include "Wlfw.h"
#include "AthProvision.h"
#include <sys/errno.h>
namespace t733::glink {
struct AthWire {
    AthProvision *driver=nullptr;
    bool bind(AthProvision &session){
        if(driver || announced || sent || session.phase!=AthProvision::Phase::Discover ||
           session.txn || session.pending || !session.hardwareReady())return false;
        driver=&session;
        return true;
    }
    unsigned payload[2]{};
    unsigned sent=0,replies=0,resumes=0,txn=0,message=0;
    bool announced=false,busy=false,resume=false;
    bool ready()const{
        return announced && !busy && !resume && sent==replies &&
            (driver?driver->phase==AthProvision::Phase::Off:sent==2);
    }
    bool announce(const Wlfw &fw){
        if(announced || !fw.port)return true;
        if(fw.port!=10)return false;
        const int rc=t733_wlfw_announce(0x45,0x301,13,fw.port);
        if(rc==EAGAIN)return true; // lookup has not been installed yet
        announced=!rc;
        return announced;
    }
    bool ack(RemoteIntents &pool,unsigned id,bool reuse){
        if(!busy || !pool.ack(id,reuse))return false;
        busy=false;
        return true;
    }
    // Only after RX_DONE_REUSE was published and read back successfully.
    bool receive(Wlfw &fw,const unsigned *p,unsigned len){
        if(!p || len<20 || len>2048 || (len&3))return false;
        unsigned h,n,confirm;
        if(p[0]==1 && len>=36 && p[1]==1){
            if(p[2]!=13 || p[3]!=10 || p[6]!=1 || p[7]!=0x4000)return false;
            h=32;confirm=p[4];n=p[5];
        }else if((p[0]&65535)==0x103){
            if(p[2]!=0xa000d || p[3]!=0x40000001)return false;
            h=16+(p[0]>>24);confirm=(p[0]>>16)&255;n=p[1];
        }else{
            if(!fw.receive(p,len,13))return false;
            return announce(fw);
        }
        if(!announced || confirm>1 || (resume && confirm) ||
           (h&3) || n<7 || n>2048 || h+((n+3)&~3u)!=len)return false;
        const auto *q=reinterpret_cast<const unsigned char *>(p)+h;
        if(q[0]==4 && driver){
            if(!driver->indication(q,n) || t733_wlfw_deliver(13,10,q,n))return false;
            resume|=confirm!=0;
            return true;
        }
        if(n<14 || sent!=replies+1 || q[0]!=2 || Wlfw::get16(q+1)!=txn || Wlfw::get16(q+3)!=message ||
           Wlfw::get16(q+5)!=n-7 || q[7]!=2 || Wlfw::get16(q+8)!=4 || Wlfw::get32(q+10))return false;
        for(unsigned i=14;i<n;){
            if(n-i<3 || q[i]==2)return false;
            unsigned size=Wlfw::get16(q+i+1);
            if(size>n-i-3)return false;
            i+=3+size;
        }
        if(driver && !driver->response(fw,q,n))return false;
        if(t733_wlfw_deliver(13,10,q,n))return false;
        ++replies;
        resume|=confirm!=0;
        return true;
    }
    // The caller provides an empty turn on a drained 16 KiB ring.
    bool build(Wlfw &fw,unsigned *&out,unsigned &limit,unsigned &count){
        if(count || limit<18 || !announce(fw))return false;
        if(!announced || busy || (!resume && ((!driver && sent==2) || replies!=sent)))return true;
        unsigned length=resume?20:7;
        if(driver && !resume){
            if(driver->phase==AthProvision::Phase::Failed)return false;
            if(!driver->pending){
                int n=t733_wlfw_take(driver->frame+12,AthProvision::maxPayload);
                if(!n)return true;
                if(n<7 || !driver->request(reinterpret_cast<unsigned char *>(driver->frame+12),n))return false;
                driver->pending=n;
            }
            length=driver->pending;
        }
        const unsigned bytes=32+((length+3)&~3u);
        auto choice=fw.pool.choose(bytes);
        if(!choice.bytes)return true;
        if(!resume && !driver){
            payload[0]=payload[1]=0;
            int n=t733_wlfw_take(payload,7);
            if(!n)return true;
            if(n!=7)return false;
            const auto *q=reinterpret_cast<const unsigned char *>(payload);
            txn=Wlfw::get16(q+1);
            message=Wlfw::get16(q+3);
            if(q[0] || Wlfw::get16(q+5) || message!=(sent?0x4cu:0x24u))return false;
        }
        if(!fw.pool.submit(bytes,choice.id))return false;
        if(driver && !resume){
            out=driver->frame;
            limit=AthProvision::maxWords;
            txn=driver->txn;
            message=driver->msg;
            driver->pending=0;
        }
        count=4+((bytes+7)&~7u)/4;
        if(count>limit || count*4<48+length)return false;
        out[0]=0x10009;out[1]=choice.id;out[2]=bytes;out[3]=0;
        out[4]=1;out[5]=resume?7:1;out[6]=1;out[7]=0x4000;
        out[8]=0;out[9]=length;out[10]=13;out[11]=10;
        if(resume){
            out[12]=7;out[13]=1;out[14]=0x4000;out[15]=out[16]=0;
            ++resumes;
            resume=false;
        }else{
            if(!driver){out[12]=payload[0];out[13]=payload[1];}
            ++sent;
        }
        memset(reinterpret_cast<unsigned char *>(out)+48+length,0,count*4-48-length);
        busy=true;
        return true;
    }
};
}

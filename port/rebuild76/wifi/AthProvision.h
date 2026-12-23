// T733 WLFW ordering and byte checks. Only used by a lifecycle worker after
// it owns the mapped DMA pool, board selection, radio and GLINK endpoint.
// The default query client never enables provisioning.
#pragma once
#include "AthRegisters.h"
#include "BoardTransfer.h"
#include "FirmwareEvents.h"
#include "Wlfw.h"
#include <string.h>
namespace t733::glink {
struct AthProvision {
    using Byte=unsigned char;
    using File=BoardTransfer::File;
    enum class Phase {Discover, Files, WaitInit, Calibrate, WaitReady, Ini, Config, Normal, Active, Off, Failed};
    static constexpr unsigned maxPayload=6189,maxWords=1560;
    unsigned frame[maxWords]{};
    Byte expected[maxPayload]{},mode[18]{};
    unsigned pending=0,txn=0,stage=0,msg=0;
    BoardTransfer db,bdf;
    FirmwareEvents events{};
    Phase phase=Phase::Discover;
    bool (*hardwareReady)();
    bool configured=false;
    AthProvision(const Byte *rules,unsigned rulesLen,const Byte *board,unsigned boardLen,bool (*ready)()):
        db(rules,rulesLen,255,File::Regdb),bdf(board,boardLen,255,File::Board),hardwareReady(ready){
        if(!rules || !board || rules==board || rulesLen!=24278 || boardLen!=59900 || !ready || !ready())reject();
    }
    bool reject(){phase=Phase::Failed;return false;}
    static bool config(const Byte *q,unsigned n){
        // WCN6750 Linux 7.0.14 target CE, service and shadow v2 values.
        // Shadow entries are firmware offsets. Never use them as CPU addresses.
        static constexpr unsigned pipes[]={
            0,2,32,2048,0, 1,1,32,2048,0, 2,1,32,2048,0,
            3,2,32,2048,0, 4,2,256,256,8, 5,1,32,2048,0,
            6,3,32,16384,0, 7,4,0,0,8, 8,3,32,16384,0
        };
        static constexpr unsigned services[]={
            260,2,3, 260,1,2, 258,2,3, 258,1,2, 257,2,3, 257,1,2,
            259,2,3, 259,1,2, 256,2,3, 256,1,2, 1,2,0, 1,1,2, 768,2,4, 768,1,1
        };
        static constexpr unsigned shadow[]={
            0xa3b02c,0xa3b034,0xa3b03c,0xa3b044,0xa3b05c,0xa3b018,0xa3b010,0xa3b074,
            0xa46000,0xa46008,0xa46010,0xa46018,0xa46034,0xa370b0,0xa37018,
            0xa370c4,0xa370cc,0xa370d4,0xa370dc,0xa370e4,
            0x1b80400,0x1b83400,0x1b8340c,0x1b85400,0x1b8540c,
            0x1b86400,0x1b88400,0x1b8b400,0x1b8b40c,0x1b8e400
        };
        if(!q || n!=493 || memcmp(q+7,"\x10\x03\0WIN",6))return false;
        unsigned pos=13;
        auto array=[&](unsigned tag,unsigned count,const unsigned *table,unsigned size){
            if(size+4>n-pos || q[pos]!=tag || Wlfw::get16(q+pos+1)!=size+1 ||
               q[pos+3]!=count)return false;
            pos+=4;
            for(unsigned i=0;i<size/4;i++,pos+=4)
                if(Wlfw::get32(q+pos)!=table[i])return false;
            return true;
        };
        return array(17,9,pipes,sizeof(pipes)) && array(18,14,services,sizeof(services)) &&
               array(20,30,shadow,sizeof(shadow)) && pos==n;
    }
    static bool discovery(const Byte *q,unsigned n,unsigned step){
        static const Byte reg[]={16,1,0,1,21,4,0,0x4c,0x45,0x4e,0x4b,24,1,0,1,27,1,0,1};
        static const Byte host[]={16,4,0,1,0,0,0,20,1,0,1,26,1,0,0,28,1,0,0};
        if(!step)return n==7+sizeof(reg) && !memcmp(q+7,reg,sizeof(reg));
        if(step==1)return n==7+sizeof(host) && !memcmp(q+7,host,sizeof(host));
        return n==7;
    }
    bool request(const Byte *q,unsigned n){
        if(phase==Phase::Failed || phase==Phase::Off || msg || !q || n<7 || n>maxPayload ||
           q[0] || Wlfw::get16(q+1)!=txn+1 || Wlfw::get16(q+5)!=n-7)return reject();
        ++txn;
        msg=Wlfw::get16(q+3);
        if(phase!=Phase::Active && !hardwareReady())return reject();
        if(phase==Phase::Discover){
            if(stage>=4 || msg!=Wlfw::message(stage) || !discovery(q,n,stage))return reject();
        }else if(phase==Phase::Files){
            auto &file=db.finished()?bdf:db;
            if(msg!=0x25 || file.encode(expected,sizeof(expected),txn)!=n || memcmp(expected,q,n))return reject();
        }else if(phase==Phase::Ini){
            if(msg!=0x2f || n!=11 || Wlfw::get32(q+7)!=0x01000110)return reject();
        }else if(phase==Phase::Config){
            if(msg!=0x23 || !config(q,n))return reject();
        }else{
            unsigned value;
            if(phase==Phase::Calibrate)value=7;
            else if(phase==Phase::Normal)value=0;
            else if(phase==Phase::Active)value=4;
            else return reject();
            if(msg!=0x22 || n!=18 || q[7]!=1 || Wlfw::get16(q+8)!=4 ||
               Wlfw::get32(q+10)!=value || Wlfw::get32(q+14)!=0x110)return reject();
            memcpy(mode,q,18);
            if(value==4 && !t733_regs_revoke())return reject(); // bus_quiet must have drained its threads
        }
        return true;
    }
    bool indication(const Byte *q,unsigned n){
        if(phase==Phase::Failed || !q || n<7 || q[0]!=4)return reject();
        const unsigned id=Wlfw::get16(q+3);
        if(id==0x38){
            if(events.init || (phase!=Phase::WaitInit &&
               !(phase==Phase::Files && bdf.pending && bdf.offset+bdf.pending==bdf.length)))return reject();
        }else if(id==0x21 || id==0x3e){
            if((phase!=Phase::WaitReady && !(phase==Phase::Calibrate && msg==0x22)) ||
               (id==0x21?events.ready:events.cal))return reject();
        }else return reject();
        if(!events.accept(q,n))return reject();
        if(id==0x38 && phase==Phase::WaitInit)phase=Phase::Calibrate;
        if(id==0x21 && phase==Phase::WaitReady)phase=Phase::Ini;
        return true;
    }
    // Called after transport validates the envelope and before the client
    // wakes up. No register reads or writes here.
    bool response(Wlfw &fw,const Byte *q,unsigned n){
        if(phase==Phase::Failed || !msg || !q || n<14 || n>2048 || q[0]!=2 ||
           Wlfw::get16(q+1)!=txn || Wlfw::get16(q+3)!=msg || Wlfw::get16(q+5)!=n-7 ||
           q[7]!=2 || Wlfw::get16(q+8)!=4 || Wlfw::get32(q+10))return reject();
        if(phase==Phase::Discover){
            fw.sent=txn;
            if(!fw.response(q,n) || fw.fwStatus)return reject();
            if(++stage==4){
                if(fw.chip!=1 || fw.board!=255 || fw.fields!=5 || !fw.cprPresent ||
                   fw.cprMv!=949 || fw.chainPresent || fw.barHigh ||
                   fw.barLow!=0x61e00000 || fw.barSize!=0x200000)return reject();
                phase=Phase::Files;
            }
        }else if(phase==Phase::Files){
            auto &file=db.finished()?bdf:db;
            if(!file.acknowledge(q,n))return reject();
            if(bdf.finished())phase=events.init?Phase::Calibrate:Phase::WaitInit;
        }else if(n!=14)return reject();
        else if(phase==Phase::Calibrate)phase=events.ready?Phase::Ini:Phase::WaitReady;
        else if(phase==Phase::Ini)phase=Phase::Config;
        else if(phase==Phase::Config){configured=true;phase=Phase::Normal;}
        else if(phase==Phase::Normal){
            if(!hardwareReady() || !t733_regs_activate(fw.barLow,fw.barSize,events.init==1 && events.ready==1,
                                                      configured,mode,sizeof(mode),q,n))return reject();
            phase=Phase::Active;
        }else if(phase==Phase::Active)phase=Phase::Off;
        else return reject();
        msg=0;
        return true;
    }
};
}

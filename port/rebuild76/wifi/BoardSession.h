// Host-testable WLFW board provisioning. No MMIO or wireless operations.
// Call only after the four WLFW requests, with a checked board/antenna pairing.
#pragma once
#include "BoardTransfer.h"
namespace t733 {
class BoardSession {
public:
    using Byte=BoardTransfer::Byte;
    static constexpr unsigned maxBytes=6240; // 16 GLINK, 32 QRTR, 6189 QMI, padding
    BoardSession(const Byte *db,unsigned dbBytes,const Byte *bdf,unsigned bdfBytes,
                 unsigned board,unsigned antenna,unsigned port):
        regdb(db,dbBytes,board,BoardTransfer::File::Regdb),
        config(bdf,bdfBytes,board,BoardTransfer::File::Board),
        remotePort(port) {
        failed=!BoardTransfer::filename(board,antenna) || !db || !bdf ||
               dbBytes!=24278 || bdfBytes!=59900 || !port || port==65535 || port>=0xfffffffeu;
    }
    // An explicit regulatory-only session never advances to an antenna file.
    BoardSession(const Byte *db,unsigned dbBytes,unsigned port):
        regdb(db,dbBytes,255,BoardTransfer::File::Regdb),
        config(nullptr,0,255,BoardTransfer::File::Board),remotePort(port),regOnly(true) {
        failed=!db || dbBytes!=24278 || port!=10;
    }
    unsigned accepted() const {return regdb.offset;}
    unsigned boardBytes() const {return config.offset;}
    unsigned segments() const {return regdb.seq+config.seq;}
    bool complete()const{return !failed && !blocked && !outstanding && regdb.finished() && (regOnly || config.finished());}
    bool error()const{return failed;}
    unsigned needed()const{
        if(failed || blocked || outstanding || (regOnly && regdb.finished()) || config.finished())return 0;
        const auto &file=current();
        unsigned n=file.length-file.offset;
        if(n>BoardTransfer::segment)n=BoardTransfer::segment;
        return 32+((BoardTransfer::overhead+n+3)&~3u);
    }
    // capacity and ringFree count bytes; peerCapacity counts only the QRTR packet.
    unsigned build(unsigned *out,unsigned capacity,unsigned ringFree,unsigned peerCapacity,unsigned id){
        const unsigned bytes=needed(), padded=(bytes+7)&~7u;
        if(!out || !bytes || capacity<16+padded || ringFree<32+padded ||
           ringFree>16384 || (ringFree&7) || peerCapacity<bytes)return 0;
        auto &file=regdb.finished()?config:regdb;
        unsigned n=file.encode(reinterpret_cast<Byte *>(out+12),capacity-48,txn);
        if(!n || 32+((n+3)&~3u)!=bytes){failed=true;return 0;}
        for(unsigned i=48+n;i<16+padded;++i)reinterpret_cast<Byte *>(out)[i]=0;
        out[0]=0x10009;out[1]=id;out[2]=bytes;out[3]=0;
        out[4]=1;out[5]=1;out[6]=1;out[7]=0x4000;
#if defined(WPSS_VERSION) && WPSS_VERSION == 20
        // Same single in-flight exchange as WPSS19, for both files.
        out[8]=0;
#elif defined(WPSS_VERSION) && WPSS_VERSION == 19
        // Scion WCN6750 qrtr_out_packet leaves confirm clear. Keep one
        // outstanding file segment and wait for both acknowledgements.
        out[8]=regOnly?0:unsigned(++flow==5);
#else
        out[8]=++flow==5;
#endif
        out[9]=n;out[10]=13;out[11]=remotePort;
        blocked=out[8]!=0;
        outstanding=true;activeId=id;delivered=answered=false;
        return 16+padded;
    }
    bool delivery(unsigned id){
        if(failed || !outstanding || delivered || id!=activeId)return reject();
        delivered=true;advance();return true;
    }
    bool response(const Byte *q,unsigned n){
        if(failed || !outstanding || answered)return reject();
        auto &file=regdb.finished()?config:regdb;
        if(!file.acknowledge(q,n))return reject();
        answered=true;advance();return true;
    }
    // Invoked only after the outer QRTR endpoint and the type-7 header passed validation.
    bool resume(const unsigned *payload,unsigned n){
        if(failed || !blocked || !payload || n!=20 || payload[0]!=7 ||
           payload[1]!=13 || payload[2]!=remotePort)return reject();
        flow=0;blocked=false;return true;
    }
private:
    BoardTransfer regdb,config;
    unsigned remotePort,txn=5,flow=4,activeId=0;
    bool regOnly=false,failed=false,blocked=false,outstanding=false,delivered=false,answered=false;
    const BoardTransfer &current()const{return regdb.finished()?config:regdb;}
    void advance(){if(delivered && answered){outstanding=false;++txn;}}
    bool reject(){failed=true;return false;}
};
}

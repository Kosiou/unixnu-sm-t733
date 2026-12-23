// WLFW indications, based on Samsung cnss_utils/wlan_firmware_service_v01.c.
// Parse metadata only. Never follow an address supplied in an indication.
#pragma once
namespace t733 {
struct FirmwareEvents {
    using Byte=unsigned char;
    unsigned ready=0,init=0,cal=0,msa=0,pins=0;
    static unsigned u16(const Byte *p){return unsigned(p[0])|(unsigned(p[1])<<8);}
    bool accept(const Byte *q,unsigned n){
        if(!q || n<7 || n>28 || q[0]!=4 || u16(q+5)!=n-7)return false;
        const unsigned id=u16(q+3);
        unsigned *counter=nullptr;
        unsigned sizes[3]{};
        switch(id){
        case 0x21:counter=&ready;break;
        case 0x38:case 0x2b:
            counter=id==0x38?&init:&msa;sizes[0]=4;sizes[1]=2;break;
        case 0x3e:counter=&cal;sizes[0]=8;break;
        case 0x2c:counter=&pins;sizes[0]=sizes[1]=sizes[2]=4;break;
        default:return false;
        }
        for(unsigned i=7;i<n;){
            if(n-i<3)return false;
            const unsigned tag=unsigned(q[i])-16,len=u16(q+i+1);
            if(tag>=3 || !len || len!=sizes[tag] || len>n-i-3)return false;
            sizes[tag]=0;i+=3+len;
        }
        if(*counter>=32)return false;
        ++*counter;
        return true;
    }
};
}

// Single GLINK sender. Select the smallest adequate remote buffer as in
// Samsung qcom_glink_send. RX_DONE_REUSE keeps the original capacity.
#pragma once
namespace t733 {
namespace glink {
class RemoteIntents {
public:
    struct Slot { unsigned bytes=0,id=0; };
    static constexpr unsigned limit=64;
    unsigned available(unsigned need)const{
        unsigned n=0;
        for(unsigned i=0;i<count;++i)if(i!=active && slots[i].bytes>=need)++n;
        return n;
    }
    bool add(unsigned bytes,unsigned id) {
        if(!bytes || count==limit)return false;
        for(unsigned i=0;i<count;++i)if(slots[i].id==id)return false;
        slots[count++]={bytes,id};
        return true;
    }
    Slot choose(unsigned bytes)const{
        Slot best{};
        if(!bytes || active!=limit)return best;
        for(unsigned i=0;i<count;++i){
            const auto &s=slots[i];
            if(s.bytes>=bytes && (!best.bytes || s.bytes<best.bytes ||
               (s.bytes==best.bytes && s.id<best.id)))best=s;
        }
        return best;
    }
    bool submit(unsigned bytes,unsigned id){
        if(active!=limit || !bytes)return false;
        for(unsigned i=0;i<count;++i){
            if(slots[i].id==id && slots[i].bytes>=bytes){
                active=i;
                return true;
            }
        }
        return false;
    }
    bool ack(unsigned id,bool reuse){
        if(active==limit || slots[active].id!=id)return false;
        if(!reuse){--count;slots[active]=slots[count];}
        active=limit;
        return true;
    }
private:
    Slot slots[limit]{};
    unsigned count=0,active=limit;
};
}
}

#include "AthReturn.h"
enum { Pending, Owned, Requested, Clean, Failed };
static unsigned state;
static unsigned current(void){return __atomic_load_n(&state,__ATOMIC_ACQUIRE);}
static bool transition(unsigned from,unsigned to){
    return __atomic_compare_exchange_n(&state,&from,to,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}
bool t733_radio_claim(void){return transition(Pending,Owned);}
bool t733_radio_owned(void){
    unsigned s=current();
    return s==Owned || s==Requested;
}
bool t733_radio_requested(void){return current()==Requested;}
void t733_radio_finish(bool clean){
    // Called once, by the owner after the final hardware readback. A request
    // racing the last check must never overwrite a failure with success.
    unsigned target=clean?Clean:Failed;
    if(!transition(Owned,target)) (void)transition(Requested,target);
}
enum t733_return_state t733_radio_request(void){
    // An early request permanently prevents a delayed worker from booting WPSS.
    if(transition(Pending,Clean))return T733_RADIO_SAFE;
    (void)transition(Owned,Requested);
    switch(current()){
    case Clean:return T733_RADIO_SAFE;
    case Requested:return T733_RADIO_WAIT;
    default:return T733_RADIO_FAULT;
    }
}

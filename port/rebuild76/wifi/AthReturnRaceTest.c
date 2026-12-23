// Only the test can reinitialize the static one-shot state between simulated boots.
#include "AthReturn.c"
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
enum { rounds=10000 };
static pthread_barrier_t barrier;
static bool won;
static void rendezvous(void){
    int rc=pthread_barrier_wait(&barrier);
    assert(!rc || rc==PTHREAD_BARRIER_SERIAL_THREAD);
}
static void *platform(void *arg){
    (void)arg;
    for(unsigned i=0;i<rounds;++i){
        rendezvous();
        won=t733_radio_claim();
        if(won && (i&2))t733_radio_finish(i&1);
        rendezvous();
    }
    return NULL;
}
int main(void){
    pthread_t worker;
    assert(!pthread_barrier_init(&barrier,NULL,2));
    assert(!pthread_create(&worker,NULL,platform,NULL));
    for(unsigned i=0;i<rounds;++i){
        __atomic_store_n(&state,Pending,__ATOMIC_RELEASE);
        rendezvous();
        enum t733_return_state s=t733_radio_request();
        rendezvous();
        assert(!t733_radio_claim());
        if(!won)assert(s==T733_RADIO_SAFE && !t733_radio_owned());
        else{
            if(!(i&2)){
                assert(s==T733_RADIO_WAIT && t733_radio_requested());
                t733_radio_finish(i&1);
            }
            enum t733_return_state expected=(i&1)?T733_RADIO_SAFE:T733_RADIO_FAULT;
            assert((s==T733_RADIO_WAIT || s==expected) && t733_radio_request()==expected);
        }
    }
    assert(!pthread_join(worker,NULL));
    assert(!pthread_barrier_destroy(&barrier));
}

#include "AthTransport.h"
#include <sys/hakios.qmi.h>
#include <assert.h>
#include <errno.h>
#include <pthread.h>
static void *wait_reply(void *arg){
    assert(hakios_qmi_txn_wait_ms(arg,20)==-ETIMEDOUT);
    return NULL;
}
#include <string.h>
static int seen;
static int arrive(struct qmi_handle *qmi,struct qmi_service *s){
    assert(s->service==0x45 && s->version==1 && s->instance==3 && s->node==13 && s->port==10);
    ++seen;
    return hakios_qmi_connect(qmi->sock,s->node,s->port);
}
int main(void){
    struct qmi_handle h={},second={};
    const struct qmi_ops ops={.new_server=arrive};
    const struct qmi_elem_info request[]={{.data_type=QMI_EOTI}};
    const struct qmi_elem_info reply[]={
        {QMI_STRUCT,1,sizeof(struct qmi_response_type_v01),NO_ARRAY,2,0,qmi_response_type_v01_ei},
        {.data_type=QMI_EOTI}
    };
    assert(!hakios_qmi_handle_init_transport(&h,2048,&ops,NULL,t733_wlfw_ops()));
    assert(hakios_qmi_handle_init_transport(&second,2048,&ops,NULL,t733_wlfw_ops())==-ENXIO);
    assert(t733_wlfw_announce(0x45,0x301,13,10)==EAGAIN);
    assert(qmi_add_lookup(&h,0x45,1,2)==-EINVAL);
    assert(!qmi_add_lookup(&h,0x45,1,3));
    assert(t733_wlfw_announce(0x45,0x301,13,11)==EINVAL);
    assert(!t733_wlfw_announce(0x45,0x301,13,10) && seen==1);
    assert(t733_wlfw_announce(0x45,0x301,13,10)==EALREADY);
    uint8_t packet[32]={};
    for(unsigned k=0;k<2;++k){
        struct qmi_txn txn={},other={};
        struct qmi_response_type_v01 out={1,1};
        assert(qmi_txn_init(&h,&txn,reply,&out)>=0);
        assert(!qmi_send_request(&h,NULL,&txn,0x24,0,request,&out));
        assert(t733_wlfw_take(packet,6)==-EMSGSIZE);
        assert(t733_wlfw_take(packet,sizeof(packet))==7 && packet[3]==0x24);
        assert(!t733_wlfw_take(packet,sizeof(packet)));
        assert(qmi_txn_init(&h,&other,reply,&out)>=0);
        assert(qmi_send_request(&h,NULL,&other,0x25,0,request,&out)==-EBUSY);
        qmi_txn_cancel(&other);
        uint8_t rx[]={2,packet[1],packet[2],0x25,0,7,0,2,4,0,0,0,0,0};
        assert(t733_wlfw_deliver(13,10,rx,sizeof(rx))==EPROTO);
        rx[3]=0x24;
        assert(t733_wlfw_deliver(13,11,rx,sizeof(rx))==EINVAL);
        assert(t733_wlfw_deliver(13,10,rx,13)==EINVAL);
        assert(!t733_wlfw_deliver(13,10,rx,sizeof(rx)));
        assert(t733_wlfw_deliver(13,10,rx,sizeof(rx))==EPROTO);
        assert(hakios_qmi_txn_wait_ms(&txn,10)==14 && !out.error && !out.result);
    }
    struct qmi_txn last={};
    struct qmi_response_type_v01 out={1,1};
    assert(qmi_txn_init(&h,&last,reply,&out)>=0);
    assert(!qmi_send_request(&h,NULL,&last,0x24,0,request,&out));
    pthread_t waiter;
    assert(!pthread_create(&waiter,NULL,wait_reply,&last));
    lx_os_wlfw_quiesce();
    lx_os_wlfw_quiesce();
    assert(!t733_wlfw_take(packet,sizeof(packet)));
    assert(qmi_add_lookup(&h,0x45,1,3)==-ENXIO);
    const uint8_t late[]={2,3,0,0x24,0,7,0,2,4,0,0,0,0,0};
    assert(t733_wlfw_deliver(13,10,late,sizeof(late))==ENXIO);
    assert(!pthread_join(waiter,NULL));
    qmi_handle_release(&h);
    assert(t733_wlfw_announce(0x45,0x301,13,10)==EAGAIN && seen==1);
}

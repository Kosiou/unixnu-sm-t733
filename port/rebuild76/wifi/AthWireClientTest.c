#include "AthTransport.h"
#include <sys/hakios.qmi.h>
#include <assert.h>
#include <string.h>
#include "linux_messages.h"
static unsigned found;
static struct qmi_handle h;
static struct qmi_txn txn;
static struct qmi_response_type_v01 out;
static int arrive(struct qmi_handle *qmi,struct qmi_service *s){
    ++found;
    assert(s->node==13 && s->port==10 && s->service==0x45);
    return hakios_qmi_connect(qmi->sock,s->node,s->port);
}
static unsigned events;
static void event(struct qmi_handle *client, struct sockaddr_qrtr *from,struct qmi_txn *t,const void *data){
    assert(client==&h && t->qmi==&h && data && from->sq_node==13 && from->sq_port==10);
    ++events;
}
unsigned notifications(void){return events;}
void start_client(void){
    static const struct qmi_msg_handler handlers[]={
        {QMI_INDICATION,0x38,qmi_wlfw_fw_init_done_ind_msg_v01_ei,1,event},{QMI_INDICATION,0x3e,qmi_wlanfw_cold_boot_cal_done_ind_msg_v01_ei,1,event},
        {QMI_INDICATION,0x21,qmi_wlanfw_fw_ready_ind_msg_v01_ei,1,event},{0}
    };
    static const struct qmi_ops ops={.new_server=arrive};
    hakios_qmi_set_transport(t733_wlfw_ops());
    assert(!qmi_handle_init(&h,8192,&ops,handlers));
    assert(!qmi_add_lookup(&h,0x45,1,3));
}
void send_data(unsigned msg,const uint8_t *data,unsigned n){
    // Construct a Linux request with the pinned tables and re-encode it
    // through the real QMI sender. The fake peer compares every output byte.
    static const struct qmi_elem_info empty[]={{.data_type=QMI_EOTI}};
    const struct qmi_elem_info *req=NULL;
    union {
        struct qmi_wlanfw_ind_register_req_msg_v01 reg;
        struct qmi_wlanfw_host_cap_req_msg_v01 host;
        struct qmi_wlanfw_cap_req_msg_v01 cap;
        struct qmi_wlanfw_device_info_req_msg_v01 dev;
        struct qmi_wlanfw_bdf_download_req_msg_v01 bdf;
        struct qmi_wlanfw_wlan_ini_req_msg_v01 ini;
        struct qmi_wlanfw_wlan_cfg_req_msg_v01 cfg;
        struct qmi_wlanfw_wlan_mode_req_msg_v01 mode;
    } request={0};
    switch(msg){
        case 0x20:req=qmi_wlanfw_ind_register_req_msg_v01_ei;break;
        case 0x34:req=qmi_wlanfw_host_cap_req_msg_v01_ei;break;
        case 0x24:req=qmi_wlanfw_cap_req_msg_v01_ei;break;
        case 0x4c:req=qmi_wlanfw_device_info_req_msg_v01_ei;break;
        case 0x25:req=qmi_wlanfw_bdf_download_req_msg_v01_ei;break;
        case 0x2f:req=qmi_wlanfw_wlan_ini_req_msg_v01_ei;break;
        case 0x23:req=qmi_wlanfw_wlan_cfg_req_msg_v01_ei;break;
        case 0x22:req=n?qmi_wlanfw_wlan_mode_req_msg_v01_ei:empty;break;
        default:assert(false);
    }
    uint8_t wire[6189]={0,1,0,(uint8_t)msg,0,(uint8_t)n,(uint8_t)(n>>8)};
    assert(n<=6182);
    if(n)memcpy(wire+7,data,n);
    assert(hakios_qmi_decode(wire,7+n,req,&request)==(int)n+7);
    static const struct qmi_elem_info reply[]={
        {QMI_STRUCT,1,sizeof(struct qmi_response_type_v01),NO_ARRAY,2,0,qmi_response_type_v01_ei},
        {.data_type=QMI_EOTI}
    };
    out=(struct qmi_response_type_v01){1,1};
    assert(found==1 && qmi_txn_init(&h,&txn,reply,&out)>=0);
    assert(!qmi_send_request(&h,NULL,&txn,msg,n,req,&request));
}
void send_query(unsigned msg){send_data(msg,NULL,0);}
void end_query(bool success){
    if(success)assert(hakios_qmi_txn_wait_ms(&txn,10)>=14 && !out.result && !out.error);
    else {assert(out.result==1);qmi_txn_cancel(&txn);}
}
void close_client(void){
    qmi_handle_release(&h);
    hakios_qmi_set_transport(NULL);
}

#include "AthRegisters.h"
static unsigned mapped;
static char simulated;
bool t733_dma_ready(void){return true;}
int lx_os_rproc_boot(void){return 0;}
unsigned lx_os_option(const char *name){(void)name;return 0;}
void *map_window(void){++mapped;return &simulated;}
unsigned map_count(void){return mapped;}

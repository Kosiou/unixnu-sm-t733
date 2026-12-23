// Exercise the same QMI helpers that the ath11k object imports, with no transport.
#include <sys/hakios.qmi.h>
int t733_test_qmi(void) {
    const struct qmi_elem_info reply[]={
        {QMI_STRUCT,1,sizeof(struct qmi_response_type_v01),NO_ARRAY,2,0,qmi_response_type_v01_ei},
        {.data_type=QMI_EOTI}
    };
    uint8_t bytes[14]={};
    const uint8_t expected[14]={2,5,0,0x25,0,7,0,2,4,0,1,0,0x29,0};
    struct qmi_response_type_v01 in={1,41},out={0,0};
    if(hakios_qmi_encode(QMI_RESPONSE,0x25,5,reply,&in,bytes,sizeof(bytes))!=14)return 0;
    for(unsigned i=0;i<14;i++)if(bytes[i]!=expected[i])return 0;
    if(hakios_qmi_decode(bytes,14,reply,&out)!=14 || out.result!=1 || out.error!=41)return 0;
    return hakios_qmi_decode(bytes,13,reply,&out)<0;
}
#ifdef T733_TEST_HOST
int main(void){return !t733_test_qmi();}
#endif

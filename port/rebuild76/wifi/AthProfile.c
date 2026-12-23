#include "AthProfile.h"
#include "AthController.h"
#include <sys/hakios.lx.h>
#include <sys/errno.h>
#include <string.h>
static struct t733_ath_profile config;
static unsigned state;
static bool active(void){
    return __atomic_load_n(&state,__ATOMIC_ACQUIRE)==2 && !config.stopping();
}
int t733_ath_publish(const struct t733_ath_profile *p){
    if(!p || !p->regdb || !p->board || p->board==p->regdb ||
       p->regdb_size!=24278 || p->board_size!=59900 ||
       !p->processor_up || !p->stopping || !p->dma_ready || !p->irq_ready ||
       (p->antenna!=0 && p->antenna!=1 && p->antenna!=2 && p->antenna!=10))return EINVAL;
    unsigned any=0;
    for(unsigned i=0;i<6;++i)any|=p->address[i];
    if(!any || (p->address[0]&1))return EINVAL;
    if(!p->processor_up() || p->stopping() || !p->dma_ready())return ENXIO;
    unsigned expect=0;
    if(!__atomic_compare_exchange_n(&state,&expect,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return EBUSY;
    config=*p;
    __atomic_store_n(&state,2,__ATOMIC_RELEASE);
    return 0;
}
int lx_os_firmware(const char *name,const void **data,unsigned long *size){
    if(!name || !data || !size)return EINVAL;
    *data=NULL;*size=0;
    if(!active())return ENXIO;
    if(!strcmp(name,"ath11k/WCN6750/hw1.0/board.bin")){
        *data=config.board;*size=config.board_size;
    }else if(!strcmp(name,"ath11k/WCN6750/hw1.0/regdb.bin")){
        *data=config.regdb;*size=config.regdb_size;
    }else return ENOENT;
    return 0;
}
int lx_os_rproc_boot(void){
    return active() && config.processor_up() && config.dma_ready()?0:ENXIO;
}
int lx_os_radio_address(unsigned char *address){
    if(!address || !active())return 0;
    memcpy(address,config.address,6);return 1;
}
unsigned lx_os_option(const char *name){
    if(!name)return 0;
    if(!strcmp(name,"wifi_quiet"))return 1;
    if(!strcmp(name,"wifi_ending"))return !active() || t733_driver_ending();
    if(!active())return 0;
    if(!strcmp(name,"wifi_station"))return 1;
    if(!strcmp(name,"wifi_lx"))return config.dma_ready() && config.processor_up()?2:0;
    if(!strcmp(name,"wifi_irq"))return config.irq_ready();
    return 0;
}
// Decline the upstream automatic file-based join. Only local UI requests
// may ever supply a network through the station boundary.
int lx_os_network(unsigned char *name,unsigned *n,unsigned char *passphrase,unsigned *p){
    (void)name;(void)passphrase;
    if(n)*n=0;
    if(p)*p=0;
    return 0;
}

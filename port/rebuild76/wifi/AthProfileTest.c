#include "AthProfile.h"
#include <sys/hakios.lx.h>
#include <assert.h>
#include <errno.h>
#include <string.h>
static unsigned char db[24278],board[59900];
bool t733_driver_ending(void){return false;}
static bool stopping,up,dma;
static bool stop(void){return stopping;}
static bool running(void){return up;}
static bool mapped(void){return dma;}
int main(void){
    unsigned n=32,m=64;
    assert(!lx_os_network(NULL,&n,NULL,&m) && !n && !m);
    const void *data=db;
    unsigned long size=1;
    unsigned char addr[6]={0};
    struct t733_ath_profile p={db,board,sizeof(db),sizeof(board),0,running,stop,mapped,mapped,{2,1,2,3,4,5}};
    assert(lx_os_rproc_boot()==ENXIO && !lx_os_radio_address(addr));
    assert(lx_os_firmware("board.bin",&data,&size)==ENXIO && !data && !size);
    assert(t733_ath_publish(&p)==ENXIO);
    up=true;
    assert(t733_ath_publish(&p)==ENXIO);
    dma=true;
    p.antenna=3;assert(t733_ath_publish(&p)==EINVAL);p.antenna=0;
    p.address[0]=1;assert(t733_ath_publish(&p)==EINVAL);p.address[0]=2;
    assert(!t733_ath_publish(&p) && t733_ath_publish(&p)==EBUSY);
    assert(!lx_os_firmware("ath11k/WCN6750/hw1.0/board.bin",&data,&size) && data==board && size==59900);
    assert(!lx_os_firmware("ath11k/WCN6750/hw1.0/regdb.bin",&data,&size) && data==db && size==24278);
    assert(lx_os_firmware("../board.bin",&data,&size)==ENOENT && !data && !size);
    assert(!lx_os_rproc_boot() && lx_os_radio_address(addr) && !memcmp(addr,p.address,6));
    assert(lx_os_option("wifi_lx")==2 && !lx_os_option("wifi_join") && !lx_os_option("wifi_scan"));
    dma=false;assert(lx_os_rproc_boot()==ENXIO && !lx_os_option("wifi_lx"));
    stopping=true;assert(lx_os_option("wifi_ending") && !lx_os_radio_address(addr));
}

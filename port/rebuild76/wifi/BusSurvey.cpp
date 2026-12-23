// Read-only apps SMMU and antenna cable observations. No radio-side operations.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-designated-field-initializers"
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <pexpert/pexpert.h>
#include <vm/pmap.h>
#include <string.h>
#pragma clang diagnostic pop
#include "BusSurvey.h"
extern "C" int t733_test_qmi(void);
namespace {
struct Region {
    IOMemoryMap *map=nullptr;
    ~Region(){if(map)map->release();}
    bool open(uint64_t addr,unsigned length){
        if(pmap_has_managed_page(atop_64(addr),atop_64(addr+length-1)))return false;
        auto *memory=IODeviceMemory::withRange(addr,length);
        if(!memory)return false;
        map=memory->map(kIOMapAnywhere|kIOMapInhibitCache|kIOMapReadOnly);
        memory->release();
        return map && map->getLength()==length && map->getVirtualAddress();
    }
    unsigned read(unsigned off)const{
        unsigned n=*reinterpret_cast<volatile const unsigned *>(map->getVirtualAddress()+off);
        __asm__ volatile("dsb sy" ::: "memory");
        return n;
    }
};
static bool survey(){
    Region smmu,cable;
    if(!smmu.open(0x15000000,4096) || !cable.open(0x0f112000,8192))return false;
    t733::BusSurvey first{},sample{};
    for(unsigned i=0;i<3;++i){
        if(i)IOSleep(100);
        if(!sample.capture([&](unsigned off){return smmu.read(off);},
                           [&](unsigned off){return cable.read(off);}))return false;
        if(!i)first=sample;
        else if(!first.same(sample))return false;
    }
    printf("T733 WPSS21 slots=%u banks=%u pages=%u empty=%u used=%u invalid=%u\n",
           first.slots,first.banks,first.pages,first.empty,first.used,first.invalid);
    printf("T733 WPSS21 wlan=%u wide=%u usb=%u ufs=%u dpu=%u slot=%u,%u route=%x,%x\n",
           first.wlan,first.wide,first.usb,first.ufs,first.dpu,first.slot[0],first.slot[1],first.route[0],first.route[1]);
    printf("T733 WPSS21 cable cfg=%x,%x levels=%u samples=3\n",first.cfg[0],first.cfg[1],first.level);
    return !first.invalid && !first.wide && first.usb==1 && first.ufs==1;
}
static void worker(void *,wait_result_t){
    auto *match=IOService::resourceMatching("IOBSD");
    auto *service=match?IOService::waitForMatchingService(match,60000000000ULL):nullptr;
    OSSafeReleaseNULL(match);
    bool ok=service!=nullptr;
    OSSafeReleaseNULL(service);
    if(ok)IOSleep(3000);
    int qmi=ok?t733_test_qmi():0;
    printf("T733 WPSS21 codec=%d\n",qmi);
    printf("T733 WPSS21 done=%u\n",unsigned(qmi && survey()));
    thread_terminate(current_thread());
}
}
extern "C" void t733_wpss_start(void){
    unsigned v=0;
    if(!PE_parse_boot_argn("t733-wpss-probe",&v,sizeof(v))||v!=21)return;
    thread_t t=THREAD_NULL;
    if(kernel_thread_start(worker,nullptr,&t)==KERN_SUCCESS)thread_deallocate(t);
    else printf("T733 WPSS21 done=0\n");
}

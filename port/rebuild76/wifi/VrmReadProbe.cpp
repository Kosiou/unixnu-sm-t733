// WPSS15 queries three resources after checking both the GPU and CMD DB.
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
#ifndef WPSS_VERSION
#define WPSS_VERSION 15
#endif
#include "VrmRead.h"
#if WPSS_VERSION == 16
#define WPSS_LOG "T733 WPSS16 "
#else
#define WPSS_LOG "T733 WPSS15 "
#endif
extern "C" volatile uint32_t native_adreno_a6xx_stats[24];
namespace t733 {
namespace {
#include "GpuControl.inc"
struct RscIO {
    volatile uint32_t *r;
    static void barrier() { __asm__ volatile("dsb sy" ::: "memory"); }
    uint32_t read(unsigned off) { auto v=r[off/4]; barrier(); return v; }
    void write(unsigned off,uint32_t v) { r[off/4]=v; barrier(); }
    void pause() { IOSleep(1); }
    bool ready() { return gpuReady(); }
};
}
void runVrmRead() {
    if (!gpuReady() && !requestGpu()) {printf(WPSS_LOG "done=0 control\n");return;}
    for (unsigned i=0;i<900 && !gpuReady();++i) IOSleep(100);
    printf(WPSS_LOG "gpu=%u zap=%u\n",native_adreno_a6xx_stats[0],native_adreno_a6xx_stats[16]);
    if (!gpuReady()) {printf(WPSS_LOG "done=0 gpu\n");return;}
    constexpr uint64_t dbStart=0x80860000, dbSize=0x20000;
    if(pmap_has_managed_page(atop_64(dbStart),atop_64(dbStart+dbSize-1))){
        printf(WPSS_LOG "done=0 managed_db\n");return;
    }
    auto *db=IODeviceMemory::withRange(dbStart,dbSize);
    auto *view=db ? db->map(kIOMapAnywhere|kIOMapInhibitCache|kIOMapReadOnly) : nullptr;
    OSSafeReleaseNULL(db);
    WlanResources w{},again{};
    bool valid=false;
    if(view && view->getLength()==dbSize && view->getVirtualAddress()){
        auto *p=reinterpret_cast<const volatile uint8_t *>(view->getVirtualAddress());
        valid=w.read(p,dbSize) && vrm::match(w);
        IOSleep(200);
        valid=valid && again.read(p,dbSize) && vrm::match(again);
    }
    OSSafeReleaseNULL(view);
    printf(WPSS_LOG "db=%u repeat=%x bad=%x addr=%x,%x,%x\n",unsigned(valid),w.repeated,w.bad,w.xo,w.cx,w.rf);
    if(!valid){printf(WPSS_LOG "done=0 database\n");return;}
    constexpr uint64_t start=0x18220000, bytes=0x10000;
    if (pmap_has_managed_page(atop_64(start),atop_64(start+bytes-1))) {
        printf(WPSS_LOG "done=0 managed\n");return;
    }
    auto *mem=IODeviceMemory::withRange(start,bytes);
    auto *map=mem ? mem->map(kIOMapAnywhere|kIOMapInhibitCache) : nullptr;
    OSSafeReleaseNULL(mem);
    if (map && map->getLength()==bytes && map->getVirtualAddress()) {
        RscIO io{reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress())};
        IOSleep(200);
        printf(WPSS_LOG "pre cfg=%x mask=%x irq=%x status=%x enable=%x ctrl=%x\n",
            io.read(12),io.read(equal::gpu),io.read(equal::irq),io.read(equal::status),
            io.read(equal::enable),io.read(equal::ctrl));
        vrm::Result r{};
        vrm::readAll(io,w,r);
        for(unsigned i=0;i<r.done;++i)
            printf(WPSS_LOG "index=%u addr=%x state=%x raw=%x\n",i,vrm::targets[i],r.states[i],r.replies[i]);
#if WPSS_VERSION == 16
        if(r.done==vrm::slots)
            printf(WPSS_LOG "reference=%x expected=2,2,3\n",vrm::referenceMask(r.replies));
#endif
        bool idle=vrm::idle(io);
        printf(WPSS_LOG "result=%s sent=%u complete=%u cleaned=%u polls=%u irq=%x last=%x idle=%u\n",
               r.reason,r.sent,r.done,r.cleaned,r.polls,r.irqSeen,r.last,unsigned(idle));
        printf(WPSS_LOG "done=%u\n",unsigned(r.cleaned==vrm::slots && !strcmp(r.reason,"ok") && idle));
    } else printf(WPSS_LOG "done=0 map\n");
    OSSafeReleaseNULL(map);
}
}
namespace {
static void worker(void *, wait_result_t) {
    auto *match=IOService::resourceMatching("IOBSD");
    auto *service=match ? IOService::waitForMatchingService(match,60000000000ULL) : nullptr;
    OSSafeReleaseNULL(match);
    if (service) {
        service->release();
        t733::runVrmRead();
    } else printf(WPSS_LOG "IOBSD unavailable\n");
    thread_terminate(current_thread());
}
} // namespace

extern "C" void t733_wpss_start(void) {
    unsigned enable=0;
    if (!PE_parse_boot_argn("t733-wpss-probe",&enable,sizeof(enable)) || enable!=WPSS_VERSION) return;
    static unsigned started;
    if (__atomic_exchange_n(&started,1u,__ATOMIC_ACQ_REL)) return;
    thread_t t=THREAD_NULL;
    if (kernel_thread_start(worker,nullptr,&t)==KERN_SUCCESS) thread_deallocate(t);
    else printf(WPSS_LOG "worker unavailable\n");
}

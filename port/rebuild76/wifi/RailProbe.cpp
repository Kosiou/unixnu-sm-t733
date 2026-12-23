// Guard, raise, and restore on disjoint TCS1 triplets after normal GPU startup.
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
#include "RailCycle.h"
#define WPSS_VERSION 7
#define WPSS_LOG "T733 WPSS07 "
extern "C" volatile uint32_t native_adreno_a6xx_stats[24];
namespace t733 {
namespace {
#include "GpuControl.inc"
static IOMemoryMap *mapIo(uint64_t addr, uint32_t length, bool readOnly) {
    if (pmap_has_managed_page(atop_64(addr),atop_64(addr+length-1))) return nullptr;
    auto *memory=IODeviceMemory::withRange(addr,length);
    if (!memory) return nullptr;
    auto *mapping=memory->map(kIOMapAnywhere|kIOMapInhibitCache|(readOnly?kIOMapReadOnly:0));
    memory->release();
    if (!mapping || mapping->getLength()!=length || !mapping->getVirtualAddress()) {
        if (mapping) mapping->release();
        return nullptr;
    }
    return mapping;
}
static void logStep(const char *name,const EqualResult &r) {
    printf(WPSS_LOG "step=%s result=%s submitted=%u complete=%u late=%u polls=%u irq_seen=%x cmd=%x,%x,%x\n",
        name,r.reason?r.reason:"skip",r.submitted,r.complete,r.late,r.polls,r.irqSeen,r.cmd[0],r.cmd[1],r.cmd[2]);
    printf(WPSS_LOG "post=%s cleaned=%u status=%x enable=%x wait=%x ctrl=%x mask=%x irq=%x gpu=%u\n",
        name,r.cleaned,r.status,r.enable,r.wait,r.ctrl,r.mask,r.irq,r.intact);
}
struct RscIO {
    volatile uint32_t *r;
    static void barrier() { __asm__ volatile("dsb sy" ::: "memory"); }
    uint32_t read(unsigned off) { auto v=r[off/4]; barrier(); return v; }
    void write(unsigned off,uint32_t v) { r[off/4]=v; barrier(); }
    void pause() { IOSleep(1); }
    bool ready() { return gpuReady(); }
};
}
void runRailProbe() {
    if (!gpuReady() && !requestGpu()) {printf(WPSS_LOG "done=0 control\n");return;}
    for (unsigned i=0;i<900 && !gpuReady();++i) IOSleep(100);
    printf(WPSS_LOG "gpu=%u zap=%u\n",native_adreno_a6xx_stats[0],native_adreno_a6xx_stats[16]);
    if (!gpuReady()) {printf(WPSS_LOG "done=0 gpu\n");return;}
    auto *db=mapIo(0x80860000,0x20000,true);
    if (!db) {printf(WPSS_LOG "done=0 dbmap\n");return;}
    Resources a{};
    auto result=arcResources(reinterpret_cast<const volatile uint8_t *>(db->getVirtualAddress()),0x20000,a);
    db->release();
    printf(WPSS_LOG "db=%u cx=%x/%u mx=%x/%u xo=%x/%u\n",
        unsigned(result),a.cx.addr,a.cx.level,a.mx.addr,a.mx.level,a.xo.addr,a.xo.level);
    if (result!=DbResult::Ok || !rails::expected(a)) {printf(WPSS_LOG "done=0 db\n");return;}
    auto *map=mapIo(0x18220000,0x10000,false);
    if (map) {
        RscIO io{reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress())};
        IOSleep(200);
        printf(WPSS_LOG "pre cfg=%x mask=%x irq=%x status=%x enable=%x ctrl=%x\n",
            io.read(12),io.read(equal::gpu),io.read(equal::irq),io.read(equal::status),
            io.read(equal::enable),io.read(equal::ctrl));
        auto c=rails::run(io,a);
        printf(WPSS_LOG "safe=%u raised_request=%u restored=%u retry=%u\n",
            c.safe,c.raise.submitted,c.restored,c.retry);
        logStep("guard",c.guard);
        logStep("raise",c.raise);
        logStep("restore",c.restore);
        printf(WPSS_LOG "done=%u\n",c.success);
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
        t733::runRailProbe();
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

// GPU startup and RPMh snapshots only. No WPSS commands or firmware.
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
#include "RscSnapshot.h"
#ifndef WPSS_VERSION
#define WPSS_VERSION 5
#endif
#if WPSS_VERSION == 14
#include "VrmAudit.h"
#define WPSS_LOG "T733 WPSS14 "
#elif WPSS_VERSION == 5
#define WPSS_LOG "T733 WPSS05 "
#else
#error Unexpected snapshot version
#endif
extern "C" volatile uint32_t native_adreno_a6xx_stats[24];
namespace t733 {
namespace {
#include "GpuControl.inc"
#if WPSS_VERSION == 14
#include "VrmProbe.inc"
#endif
static bool sample(const volatile uint32_t *r,unsigned n) {
    RscView v{};
    if (!readRsc(r,0x10000,v)) {
        printf(WPSS_LOG "invalid config=%x\n",v.config);
        return false;
    }
    printf(WPSS_LOG "sample=%u cfg=%x irq_en=%x irq=%x,%x\n",n,v.config,v.irqEnable,v.irqBefore,v.irqAfter);
    for (unsigned i=0;i<2;++i) {
        const auto &s=v.slots[i];
        printf(WPSS_LOG "sample=%u slot=%u ctrl=%x status=%x enabled=%x wait=%x\n",
            n,i,s.control,s.status,s.enabled,s.wait);
        printf(WPSS_LOG "sample=%u slot=%u addr017=%x,%x,%x votes017=%x,%x,%x\n",
            n,i,s.addr[0],s.addr[1],s.addr[2],s.vote[0],s.vote[1],s.vote[2]);
        const auto *c=s.commands;
        printf(WPSS_LOG "sample=%u slot=%u cmd=%x,%x,%x,%x,%x,%x,%x,%x\n",
            n,i,c[0],c[1],c[2],c[3],c[4],c[5],c[6],c[7]);
    }
    return true;
}
}
void runRscProbe() {
    if (!gpuReady() && !requestGpu()) {printf(WPSS_LOG "done=0 control\n");return;}
    for (unsigned i=0;i<900 && !gpuReady();++i) IOSleep(100);
    printf(WPSS_LOG "gpu=%u zap=%u\n",native_adreno_a6xx_stats[0],native_adreno_a6xx_stats[16]);
    if (!gpuReady()) {printf(WPSS_LOG "done=0 gpu\n");return;}
    constexpr uint64_t start=0x18220000, bytes=0x10000;
    if (pmap_has_managed_page(atop_64(start),atop_64(start+bytes-1))) {
        printf(WPSS_LOG "done=0 managed\n");return;
    }
    auto *mem=IODeviceMemory::withRange(start,bytes);
    auto *map=mem ? mem->map(kIOMapAnywhere|kIOMapInhibitCache|kIOMapReadOnly) : nullptr;
    OSSafeReleaseNULL(mem);
    unsigned count=0;
    if (map && map->getLength()==bytes && map->getVirtualAddress()) {
        const auto *r=reinterpret_cast<const volatile uint32_t *>(map->getVirtualAddress());
        for (;count<3;++count) {
            if (count) IOSleep(count==1?200:1800);
            if (!gpuReady() || !sample(r,count)) break;
#if WPSS_VERSION == 14
            if (!sampleDb(count)) break;
#endif
        }
    }
    OSSafeReleaseNULL(map);
    printf(WPSS_LOG "done=%u gpu=%u\n",count,unsigned(gpuReady()));
}
}
namespace {
static void worker(void *, wait_result_t) {
    auto *match=IOService::resourceMatching("IOBSD");
    auto *service=match ? IOService::waitForMatchingService(match,60000000000ULL) : nullptr;
    OSSafeReleaseNULL(match);
    if (service) {
        service->release();
        t733::runRscProbe();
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

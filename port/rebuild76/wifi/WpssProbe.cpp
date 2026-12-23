// Opt-in T733 diagnostic. No WPSS power, firmware, interrupt or SMEM writes.
#include "Smem.h"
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
#pragma clang diagnostic pop

namespace {
using namespace t733;
static constexpr uint64_t base=0x80900000ULL;

static void inspectOnce() {
    if (pmap_has_managed_page(atop_64(base),atop_64(base+kSmemBytes-1))) {
        printf("T733 WPSS skip managed memory range\n");
        return;
    }
    auto *memory=IODeviceMemory::withRange(base,kSmemBytes);
    if (!memory) {
        printf("T733 WPSS descriptor unavailable\n");
        return;
    }
    auto *mapping=memory->map(kIOMapAnywhere|kIOMapInhibitCache|kIOMapReadOnly);
    memory->release();
    if (!mapping || mapping->getLength()!=kSmemBytes || !mapping->getVirtualAddress()) {
        if (mapping) mapping->release();
        printf("T733 WPSS map unavailable\n");
        return;
    }
    auto *bytes=reinterpret_cast<const volatile uint8_t *>(mapping->getVirtualAddress());
    WpssState s{};
    SmemResult result=wpssInspect(bytes,kSmemBytes,s);
    mapping->release();
    // Only status and lengths. No SMEM payloads or packet contents.
    printf("T733 WPSS status=%u partition=%u in=%u out=%u peer=%u ready=%u desc=%u tx=%u rx=%u queued=%u,%u\n",
        unsigned(result),s.partition.length,s.inbound.length,s.outbound.length,
        s.peer.present,unsigned(s.peer.ready()),s.descriptor.length,s.tx.length,s.rx.length,s.queuedTx,s.queuedRx);
}

static void worker(void *, wait_result_t) {
    auto *match=IOService::resourceMatching("IOBSD");
    auto *service=match ? IOService::waitForMatchingService(match,60000000000ULL) : nullptr;
    OSSafeReleaseNULL(match);
    if (service) {
        service->release();
        inspectOnce();
    } else printf("T733 WPSS IOBSD unavailable\n");
    thread_terminate(current_thread());
}
} // namespace

extern "C" void t733_wpss_start(void) {
    unsigned enable=0;
    if (!PE_parse_boot_argn("t733-wpss-probe",&enable,sizeof(enable)) || enable!=1) return;
    static unsigned started;
    if (__atomic_exchange_n(&started,1u,__ATOMIC_ACQ_REL)) return;
    thread_t t=THREAD_NULL;
    if (kernel_thread_start(worker,nullptr,&t)==KERN_SUCCESS) thread_deallocate(t);
    else printf("T733 WPSS worker unavailable\n");
}

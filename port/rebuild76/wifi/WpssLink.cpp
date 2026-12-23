// Opt-in WPSS02 host-side init. No radio power votes or firmware loading.
#include "Link.h"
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
static void inspectOnce() {
    printf("T733 WPSS02 start\n");
    auto *db=mapIo(0x80860000,0x20000,true);
    if (db) {
        Resources a{};
        auto result=arcResources(reinterpret_cast<const volatile uint8_t *>(db->getVirtualAddress()),0x20000,a);
        db->release();
        printf("T733 WPSS02 db=%u cx=%x/%u mx=%x/%u xo=%x/%u\n",
               unsigned(result),a.cx.addr,a.cx.level,a.mx.addr,a.mx.level,a.xo.addr,a.xo.level);
    } else printf("T733 WPSS02 db unavailable\n");
    auto *mapping=mapIo(base,kSmemBytes,false);
    if (!mapping) { printf("T733 WPSS02 smem unavailable\n"); return; }
    auto *bytes=reinterpret_cast<volatile uint8_t *>(mapping->getVirtualAddress());
    auto *lock=mapIo(0x1f43000,4096,false);
    auto *ipcc=mapIo(0x408000,4096,false);
    if (lock && ipcc) {
        LinkIo io{bytes,reinterpret_cast<volatile uint32_t *>(lock->getVirtualAddress()),
                  reinterpret_cast<volatile uint32_t *>(ipcc->getVirtualAddress()+12)};
        LinkReport report{};
        printf("T733 WPSS02 acquiring lock 3\n");
        LinkResult status=publishWpss(io,report);
        printf("T733 WPSS02 link=%u low=%u high=%u plan=%u verified=%u notified=%u\n",
               unsigned(status),report.low,report.high,report.planned,report.observed,report.notified);
    } else printf("T733 WPSS02 mapping lock=%u ipcc=%u\n",unsigned(lock!=nullptr),unsigned(ipcc!=nullptr));
    if (lock) lock->release();
    if (ipcc) ipcc->release();
    IOSleep(250);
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
    if (!PE_parse_boot_argn("t733-wpss-probe",&enable,sizeof(enable)) || enable!=2) return;
    static unsigned started;
    if (__atomic_exchange_n(&started,1u,__ATOMIC_ACQ_REL)) return;
    thread_t t=THREAD_NULL;
    if (kernel_thread_start(worker,nullptr,&t)==KERN_SUCCESS) thread_deallocate(t);
    else printf("T733 WPSS worker unavailable\n");
}

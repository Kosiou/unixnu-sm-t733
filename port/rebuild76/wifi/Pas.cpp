// WPSS03, WPSS04 and WPSS08. Use PAS 6 on the original T733 firmware. No persistent radio state.
#include "Power.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-designated-field-initializers"
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#ifdef T733_ATH_QUERIES
#include <IOKit/IOMessage.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <sys/reboot.h>
#endif
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <pexpert/pexpert.h>
#include <vm/pmap.h>
#include <string.h>
#pragma clang diagnostic pop
#include "FirmwareInfo.h"
#if WPSS_VERSION >= 9
#include "PasCycle.h"
#include "ScmCall.h"
#if WPSS_VERSION >= 10
#include "GlinkVersion.h"
#if WPSS_VERSION >= 11
#include "Ipcrtr.h"
#if WPSS_VERSION >= 12
#include "WlanResources.h"
#ifdef T733_ATH_QUERIES
#include "CprTable.h"
#include "AthCycle.h"
#include "AthProfile.h"
#include "AthBoard.h"
#include "WlanReservation.h"
#ifdef T733_PEN_SUPPLY
#include "../pen/PenSupply.h"
#endif
#ifdef T733_ADSP_INFO
#include "../sensors/AdspSmem.h"
#include "../sensors/AdspPrepare.h"
#endif
#ifdef T733_AMP_INFO
extern "C" void t733_amp_clock(unsigned stage);
extern "C" void t733_amp_pins(unsigned stage);
extern "C" bool t733_amp_controller(void);
#endif
extern "C" unsigned long long lx_os_nanoseconds(void);
#ifdef T733_BT_INFO
#include "../bluetooth/T733BtLink.h"
#include "../bluetooth/T733BtRails.h"
#include "../bluetooth/T733BtPower.h"
extern "C" bool t733_bt_observe(unsigned stage);
#endif
#if defined(T733_ADSP_INFO) && defined(T733_PEN_SUPPLY)
#include "../sensors/AdspRails.h"
#include "../sensors/AdspPower.h"
#include "../sensors/AdspPas.h"
#endif
#include "AthRegistry.h"
#include "WlanCold.h"
extern "C" {
#include "AthDiagnostics.h"
#include "AthIrq.h"
}
void *operator new(size_t,void *) noexcept;
#define WPSS_LOG "T733 WLAN "
#elif WPSS_VERSION >= 18
#include "CprTable.h"
#if WPSS_VERSION == 20
#define WPSS_LOG "T733 WPSS20 "
#elif WPSS_VERSION == 19
#define WPSS_LOG "T733 WPSS19 "
#else
#define WPSS_LOG "T733 WPSS18 "
#endif
#elif WPSS_VERSION == 17
#define WPSS_LOG "T733 WPSS17 "
#elif WPSS_VERSION == 13
#define WPSS_LOG "T733 WPSS13 "
#else
#define WPSS_LOG "T733 WPSS12 "
#endif
#else
#define WPSS_LOG "T733 WPSS11 "
#endif
#else
#define WPSS_LOG "T733 WPSS10 "
#endif
#else
#define WPSS_LOG "T733 WPSS09 "
#endif
#elif WPSS_VERSION == 8
#include "PasCycle.h"
#define WPSS_LOG "T733 WPSS08 "
#elif WPSS_VERSION == 4
#define WPSS_LOG "T733 WPSS04 "
#elif WPSS_VERSION == 3
#define WPSS_LOG "T733 WPSS03 "
#else
#error Unexpected WPSS version
#endif

extern "C" volatile uint32_t native_adreno_a6xx_stats[24];
namespace t733 {
namespace {
constexpr uint64_t pil=0x9ae00000;
constexpr uint32_t span=0x1900000;
constexpr uint64_t smemBase=0x80900000;
extern "C" const uint8_t wpss_stock[];
static IOBufferMemoryDescriptor *metadata;
#ifdef T733_ATH_QUERIES
extern "C" const uint8_t wpss_regdb[],wpss_bdf[];
#elif WPSS_VERSION >= 18
extern "C" const uint8_t wpss_regdb[];
#if WPSS_VERSION == 20
extern "C" const uint8_t wpss_bdf[];
#endif
// Only one worker is ever started. Keep the large TX buffer off its stack.
static unsigned regTx[BoardSession::maxBytes/4];
#endif
struct Window {
    IOMemoryMap *map=nullptr;
    bool open(uint64_t addr,uint32_t size,IOOptionBits flags=kIOMapInhibitCache) {
        if (pmap_has_managed_page(atop_64(addr),atop_64(addr+size-1))) return false;
        auto *mem=IODeviceMemory::withRange(addr,size);
        if (!mem) return false;
        map=mem->map(kIOMapAnywhere|flags);
        mem->release();
        return map && map->getLength()==size && map->getVirtualAddress();
    }
    volatile uint32_t *regs() const {return reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress());}
    volatile uint8_t *bytes() const {return reinterpret_cast<volatile uint8_t *>(map->getVirtualAddress());}
    ~Window() { if (map) map->release(); }
};
void delay(unsigned ms) { IOSleep(ms); }
#include "GpuControl.inc"
// SCM transport adapted from NativeAdrenoA6xxZap.cpp (MIT).
/* SCM arguments follow qcom_scm-smc.c: x1 encodes argument count and type,
 * x2 onward hold PAS ID and physical addresses. An interrupted call resumes
 * with x0=1 and the secure world's x6 continuation value. */
#if WPSS_VERSION >= 9
scmcall::Result scm(uint32_t initialFunction,uint32_t info,uint64_t arg0,uint64_t arg1,uint64_t arg2)
{
    auto invoke=[&](uint64_t function,uint64_t continuation)->scmcall::Reply {
#else
int64_t scm(uint32_t initialFunction,uint32_t info,uint64_t arg0,uint64_t arg1,
    uint64_t arg2,int64_t *transport)
{
    uint64_t function=initialFunction;
    uint64_t continuation=0;
    for(unsigned attempt=0;attempt<16;++attempt) {
#endif
        register uint64_t x0 __asm__("x0")=function;
        register uint64_t x1 __asm__("x1")=info;
        register uint64_t x2 __asm__("x2")=arg0;
        register uint64_t x3 __asm__("x3")=arg1;
        register uint64_t x4 __asm__("x4")=arg2;
        register uint64_t x5 __asm__("x5")=0;
        register uint64_t x6 __asm__("x6")=continuation;
        register uint64_t x7 __asm__("x7")=0;
        __asm__ volatile("dsb sy\n\tsmc #0\n\tisb" :
            "+r"(x0),"+r"(x1),"+r"(x2),"+r"(x3),"+r"(x4),
            "+r"(x5),"+r"(x6),"+r"(x7) : :
            "x8","x9","x10","x11","x12","x13","x14","x15","x16","x17","memory","cc");
        const uint64_t result0=x0,result1=x1,result6=x6;
#if WPSS_VERSION >= 9
        return {result0,result1,result6};
    };
    return scmcall::run(initialFunction,invoke,delay);
#else
        *transport=int32_t(result0);
        if(result0==1) {
            function=1;
            continuation=result6;
            continue;
        }
        if(int32_t(result0)==-12) {
            function=initialFunction;
            continuation=0;
            IOSleep(1);
            continue;
        }
        return int32_t(result1);
    }
    return -1;
#endif
}
struct Radio {
#if WPSS_VERSION >= 9
    bool pending=false;
#endif
#if WPSS_VERSION >= 10
    glink::Probe link{};
#ifdef T733_ATH_QUERIES
    glink::QueryChannel channel{};
#elif WPSS_VERSION >= 11
    glink::Channel channel{};
#endif
    WpssState baseline{};
#endif
    Power power{};
#if WPSS_VERSION >= 8
    Resources dbValues{};
    trial::Samples samples{};
    bool idle() {
        WpssState s{};
        const bool ok=gpuReady() && wpssInspect(smem.bytes(),kSmemBytes,s)==SmemResult::Ok &&
               !s.inbound.length && !s.rx.length && s.outbound.length==340 &&
               s.descriptor.length==32 && s.tx.length==16384 && !s.queuedTx;
#if WPSS_VERSION >= 10
        if (ok && !baseline.partition.length) baseline=s;
        else if (ok && (!glink::same(s.descriptor,baseline.descriptor) || !glink::same(s.tx,baseline.tx) ||
                 !glink::same(s.partition,baseline.partition))) return false;
#endif
        return ok;
    }
#endif
    Window db,smem,ipc,lock,rsc,aop,firmware;
#ifdef T733_ATH_QUERIES
    Window tcs;
    bool linkVerified=false;
#elif WPSS_VERSION >= 18
    Window tcs;
    CprTable table{};
#if WPSS_VERSION == 20
    // No macloader override. Use the ICNSS2 default file only for provisioning.
    BoardWire regdb{wpss_regdb,24278,wpss_bdf,59900,255,0,10};
#else
    BoardWire regdb{wpss_regdb,24278,10};
#endif
    bool prepareRegdb(){
        auto read=[&](unsigned off){
            const unsigned val=tcs.regs()[off/4];
            __asm__ volatile("dsb sy" ::: "memory");
            return val;
        };
        return gpuReady() && table.inspect(read,CprTable::span,0x40100) &&
               channel.attach(regdb,regTx,sizeof(regTx));
    }
#endif
    Segment segments[7]{};
    uint64_t maddr=0;
    uint32_t pasBase=0;
    bool valid() {
        if (!t733WpssLayout(wpss_stock,mdtSize,blobSizes,pil,span,segments) || mdtSize>8192) return false;
        if (!smem.open(smemBase,kSmemBytes) || !ipc.open(0x408000,4096) || !lock.open(0x1f43000,4096)) return false;
        LinkReport r{};
        auto result=publishWpss({smem.bytes(),lock.regs(),ipc.regs()+3},r);
        printf(WPSS_LOG "link=%u verified=%u notified=%u\n",unsigned(result),r.observed,r.notified);
        if (result!=LinkResult::Published || r.observed!=340 || !r.notified) return false;
#ifdef T733_ATH_QUERIES
        linkVerified=true;
#endif
#if WPSS_VERSION == 4 || WPSS_VERSION >= 8
        if (!gpuReady() && !requestGpu()) return false;
#endif
        for (unsigned n=0;n<900 && !gpuReady();++n) {
#ifdef T733_ATH_QUERIES
            if(t733_radio_requested() || !t733_wlan_runtime_open())return false;
#endif
            IOSleep(100);
        }
        printf(WPSS_LOG "gpu=%u zap=%u\n",native_adreno_a6xx_stats[0],native_adreno_a6xx_stats[16]);
        if (!gpuReady()) return false;
        if (!db.open(0x80860000,0x20000,kIOMapReadOnly|kIOMapInhibitCache) ||
            !aop.open(0xc300000,0x400) || !rsc.open(0x18220000,0x10000) ||
            !firmware.open(pil,span,kIOMapWriteCombineCache)) {
            printf(WPSS_LOG "mapping refused\n"); return false;
        }
        Resources resources{};
        if (arcResources(db.bytes(),0x20000,resources)!=DbResult::Ok) return false;
#if WPSS_VERSION >= 12
        WlanResources vrm{};
        const bool known=vrm.read(db.bytes(),0x20000);
#if WPSS_VERSION >= 17
        if(!known || vrm.repeated!=7 || vrm.smps!=0x186 || vrm.groups!=4 || vrm.vrmCount!=66 ||
           vrm.xo!=0x40000 || vrm.cx!=0x40100 || vrm.rf!=0x40200)return false;
#endif
#if WPSS_VERSION >= 13
        printf(WPSS_LOG "resources groups=%u count=%u seen=%u invalid=%u smpb=%x\n",
               vrm.groups,vrm.vrmCount,vrm.found,vrm.bad,vrm.smps);
#endif
        printf(WPSS_LOG "vrm valid=%u xo=%x cx=%x rf=%x\n",unsigned(known),vrm.xo,vrm.cx,vrm.rf);
#endif
#if WPSS_VERSION >= 18 || defined(T733_ATH_QUERIES)
        if(!tcs.open(CprTable::base,CprTable::span,kIOMapReadOnly|kIOMapInhibitCache) ||
           (tcs.map->getVirtualAddress()&3))return false;
#endif
        power={rsc.regs(),aop.regs(),ipc.regs()+3,delay};
        bool ok=power.inspect(resources);
        printf(WPSS_LOG "power=%u slot=%u prior=%u,%u,%u mailbox=%u\n",unsigned(ok),power.slot,
               power.before.mx,power.before.cx,power.before.xo,aop.regs()[13]);
        if (!ok) return false;
#if WPSS_VERSION >= 8
        dbValues=resources;
        if (power.slot!=1 || !rails::expected(dbValues)) return false;
#endif
#if WPSS_VERSION >= 9
        auto probe=scm(0xc2000601,1,0x02000601,0,0);
        pending=probe.pending();
        if (probe.transport || probe.value!=1) return false;
#else
        int64_t transport=0;
        if (scm(0xc2000601,1,0x02000601,0,0,&transport)!=1 || transport) return false;
#endif
        pasBase=0x42000200;
        IOOptionBits opts=IOOptionBits(kIODirectionInOut)|IOOptionBits(kIOMemoryMapperNone);
        opts|=kIOMapWriteCombineCache;
        opts|=kIOMemoryPhysicallyContiguous;
        metadata=IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,opts,8192,0xfffffff000ULL);
        if (!metadata || metadata->prepare()!=kIOReturnSuccess) return false;
        IOByteCount len=0,tail=0;
        maddr=metadata->getPhysicalSegment(0,&len,kIOMemoryMapperNone);
        uint64_t last=metadata->getPhysicalSegment(4096,&tail,kIOMemoryMapperNone);
        void *ptr=metadata->getBytesNoCopy();
        if (!ptr || metadata->getLength()!=8192 || !maddr || (maddr&4095) || last!=maddr+4096 ||
            len<4096 || tail<4096 || maddr>(1ULL<<40)-8192) return false;
        memset(ptr,0,8192); memcpy(ptr,wpss_stock,mdtSize);
        __asm__ volatile("dsb sy" ::: "memory");
        WpssState s{};
        return gpuReady() && wpssInspect(smem.bytes(),kSmemBytes,s)==SmemResult::Ok &&
               !s.inbound.length && !s.rx.length && s.outbound.length==340 && !s.queuedTx;
    }
    bool pas(uint32_t op,uint32_t info,uint64_t arg1=0,uint64_t arg2=0) {
        printf(WPSS_LOG "PAS begin=%u\n",op);
#if WPSS_VERSION >= 9
        const auto r=scm(pasBase|op,info,6,arg1,arg2);
        pending=r.pending();
        printf(WPSS_LOG "SCM op=%u resumes=%u busy_retries=%u pending=%u\n",op,r.resumes,r.retries,unsigned(pending));
        if (r.transport) printf(WPSS_LOG "PAS op=%u transport=%d rc=unknown\n",op,r.transport);
        else printf(WPSS_LOG "PAS op=%u transport=0 rc=%d\n",op,r.value);
        return r.success();
#else
        int64_t transport=0;
        auto rc=scm(pasBase|op,info,6,arg1,arg2,&transport);
        printf(WPSS_LOG "PAS op=%u transport=%lld rc=%lld\n",op,transport,rc);
        return !transport && !rc;
#endif
    }
    bool init() { return gpuReady() && pas(1,0x82,maddr); }
    bool reserve() { return pas(2,3,pil,span); }
    bool copy() {
        uint32_t source=mdtSize;
        auto *target=reinterpret_cast<uint8_t *>(firmware.map->getVirtualAddress());
        for (unsigned i=0;i<7;++i) {
            const auto &s=segments[i];
            if (s.fileBytes>stockSize-source) return false;
            if (s.fileBytes) memcpy(target+s.offset,wpss_stock+source,s.fileBytes);
            if (s.memoryBytes>s.fileBytes) memset(target+s.offset+s.fileBytes,0,s.memoryBytes-s.fileBytes);
            source+=s.fileBytes;
        }
        __asm__ volatile("dsb sy" ::: "memory");
        return source==stockSize && gpuReady();
    }
    bool start() { return pas(5,1); }
#ifndef T733_ATH_QUERIES
    void observe() {
        unsigned changes=0,prev=~0u;
        for (unsigned n=0;n<200;++n) {
#if WPSS_VERSION >= 12
            IOSleep(n<3 || !samples.ready || (channel.fw.busy && !channel.fw.replies)?20:8);
#else
            IOSleep(20);
#endif
            WpssState s{};
            const auto result=wpssInspect(smem.bytes(),kSmemBytes,s);
            unsigned state=unsigned(result)|(s.inbound.length?16:0)|(s.rx.length?32:0)|
                ((s.peer.kernel&255)<<8)|((s.peer.wlan&3)<<16)|(s.peer.present<<20);
            if (state!=prev && changes<12) {
                printf(WPSS_LOG "sample=%u status=%u in=%u peer=%u kernel=%x wlan=%x ready=%u rx=%u queued=%u\n",
                    n,unsigned(result),s.inbound.length,s.peer.present,s.peer.kernel,s.peer.wlan,
                    unsigned(s.peer.ready()),s.rx.length,s.queuedRx);
                prev=state;
                ++changes;
            }
#if WPSS_VERSION >= 10
            samples.accept(result,s);
            if (samples.fault || !gpuReady()) break;
            if (result==SmemResult::Changing) continue;
            if (link.sent && (result!=SmemResult::Ok || !s.peer.ready())) {
                link.error("peer"); break;
            }
            if (samples.ready && result==SmemResult::Ok && samples.stable>=2) {
                glink::Io bus{smem.bytes(),ipc.regs()+3};
#if WPSS_VERSION >= 11
                if(link.negotiated() && link.ipcrtr) {
#if WPSS_VERSION >= 18
                    if(channel.fw.ready() && !channel.wire && !s.queuedRx && !s.queuedTx &&
                       !prepareRegdb()){channel.error("precheck");break;}
#endif
                    if(channel.poll(bus,baseline,s,link)==glink::Action::Stop) break;
                } else if(link.poll(bus,baseline,s)==glink::Action::Stop && link.failed) break;
#else
                if (link.poll(bus,baseline,s)==glink::Action::Stop) break;
#endif
            }
#elif WPSS_VERSION >= 8
            if (samples.accept(result,s) || !gpuReady()) break;
#else
            if ((s.peer.kernel&1) || (s.peer.wlan&3) || (s.peer.ready() && s.queuesPresent()) || !gpuReady()) break;
#endif
        }
    }
#endif
    bool stop() { return pas(6,1); }
};
#if WPSS_VERSION >= 8
#ifndef T733_ATH_QUERIES
static void logStep(const char *name,const EqualResult &r) {
    printf(WPSS_LOG "step=%s result=%s submitted=%u complete=%u late=%u polls=%u irq_seen=%x cmd=%x,%x,%x\n",
        name,r.reason?r.reason:"skip",r.submitted,r.complete,r.late,r.polls,r.irqSeen,r.cmd[0],r.cmd[1],r.cmd[2]);
    printf(WPSS_LOG "post=%s cleaned=%u status=%x enable=%x wait=%x ctrl=%x mask=%x irq=%x gpu=%u\n",
        name,r.cleaned,r.status,r.enable,r.wait,r.ctrl,r.mask,r.irq,r.intact);
}
#endif
struct RscIO {
    volatile uint32_t *r;
    static void barrier() { __asm__ volatile("dsb sy" ::: "memory"); }
    uint32_t read(unsigned off) { auto v=r[off/4]; barrier(); return v; }
    void write(unsigned off,uint32_t v) { r[off/4]=v; barrier(); }
    void pause() { IOSleep(1); }
    bool ready() { return gpuReady(); }
};
#endif
}
#ifdef T733_ATH_QUERIES
#include "AthBoard.inc"
#else
void runPasTest() {
    Radio radio{};
#if WPSS_VERSION >= 8
    if (!radio.valid()) {printf(WPSS_LOG "done=0 preflight\n");return;}
    IOSleep(200);
    RscIO io{radio.rsc.regs()};
    const auto r=trial::run(radio,io,radio.dbValues);
    const auto &c=r.cycle;
    const auto &s=radio.samples;
    printf(WPSS_LOG "safe=%u on=%u raised=%u init=%u started=%u stopped=%u restored=%u off=%u gpu=%u\n",
        r.safe,r.notified,c.raise.submitted,r.init,r.started,r.stopped,c.restored,r.off,unsigned(gpuReady()));
    printf(WPSS_LOG "stage=%s valid=%u reserved=%u copied=%u retry=%u cycle=%u\n",
        r.stage,r.valid,r.reserved,r.copied,c.retry,c.success);
    logStep("guard",c.guard);
    logStep("raise",c.raise);
    logStep("restore",c.restore);
    printf(WPSS_LOG "samples=%u responded=%u queues=%u ready=%u fault=%u queued=%u\n",
        s.observed,s.responded,s.queues,s.ready,s.fault,s.queued);
#if WPSS_VERSION >= 10
    const auto &g=radio.link;
    printf(WPSS_LOG "glink reason=%s cmd=%u version=%u features=%x selected=%u sent=%u ack=%u drained=%u failed=%u\n",
           g.reason,g.command,g.version,g.features,g.selected,g.sent,g.ack,g.drained,g.failed);
    printf(WPSS_LOG "channels opens=%u ipcrtr=%u cid=%u tail=%u head=%u\n",g.opens,g.ipcrtr,g.cid,g.tail,g.head);
#endif
#if WPSS_VERSION >= 11
    const auto &ch=radio.channel;
    printf(WPSS_LOG "ipcrtr reason=%s open=%u offered=%u available=%u request=%u grant=%u skipped=%u last=%u packets=%u tx=%u failed=%u\n",
           ch.reason,ch.opened,ch.offered,ch.available,ch.requested,ch.requestAck,ch.skipped,ch.last,ch.packets,ch.tx,ch.failed);
    printf(WPSS_LOG "qrtr sent=%u received=%u complete=%u drained=%u version=%u node=%u\n",
           ch.hello,ch.received,ch.complete,ch.drained,ch.peer.version,ch.peer.node);
#endif
#if WPSS_VERSION >= 12
    const auto &fw=ch.fw;
#if WPSS_VERSION >= 17
    printf(WPSS_LOG "caps cpr=%u mv=%u chain=%u streams=%u\n",
           unsigned(fw.cprPresent),fw.cprMv,unsigned(fw.chainPresent),fw.chains);
#if WPSS_VERSION >= 18
#if WPSS_VERSION == 20
    const auto &events=radio.regdb.observed();
    printf(WPSS_LOG "after_bdf idle=%u end=%u\n",ch.idleAfterBdf,unsigned(ch.observedEnd));
    printf(WPSS_LOG "bdf bytes=%u ready=%u init=%u cal=%u msa=%u pins=%u\n",
           radio.regdb.boardBytes(),events.ready,events.init,events.cal,events.msa,events.pins);
#endif
#if WPSS_VERSION >= 19
    printf(WPSS_LOG "reject type=%u length=%u tag=%u msg=%u result=%u code=%u\n",
           ch.badType,ch.badSize,ch.badTag,ch.badMsg,ch.badResult,ch.badCode);
#endif
    printf(WPSS_LOG "tcs stable=%u hits=%u peak=%u offset=%u ties=%u\n",
           unsigned(radio.table.stable),radio.table.hits,radio.table.peak,radio.table.offset,radio.table.ties);
    printf(WPSS_LOG "regdb sent=%u ack=%u replies=%u rxflow=%u txflow=%u bytes=%u payload=%u complete=%u\n",
           ch.segments,ch.deliveries,ch.answers,ch.rxFlow,ch.txFlow,ch.wireBytes,
           radio.regdb.accepted(),unsigned(radio.regdb.complete()));
    printf(WPSS_LOG "buffers need=6224 available=%u smallest=%u\n",ch.large,ch.smallest);
#else
    printf(WPSS_LOG "buffers need=6224 available=%u smallest=%u\n",
           fw.pool.available(6224),fw.pool.choose(6224).bytes);
#endif
#endif
#if WPSS_VERSION >= 13
    printf(WPSS_LOG "reuse count=%u last=%u max=%u\n",ch.reuseAcks,ch.requestSize,ch.maxRequest);
#endif
    printf(WPSS_LOG "service adverts=%u seen=%u instance=%u port=%u rx=%u type=%u free=%u\n",
           fw.adverts,fw.seen,fw.instanceSeen,fw.port,fw.rx,fw.lastType,fw.freeCount);
    printf(WPSS_LOG "qmi sent=%u replies=%u acks=%u resumed=%u indications=%u last=%u err=%u status=%u ready=%u\n",
           fw.sent,fw.replies,fw.acks,fw.resumed,fw.notices,fw.lastMsg,fw.err,fw.fwStatus,unsigned(fw.ready()));
    printf(WPSS_LOG "window high=%u low=%u\n",fw.barHigh,fw.barLow);
    printf(WPSS_LOG "target fields=%u chip=%u board=%u soc=%u bar=%u size=%u\n",
           fw.fields,fw.chip,fw.board,fw.soc,fw.barPresent,fw.barSize);
#endif
    printf(WPSS_LOG "done=%u\n",unsigned(r.safe && c.success && r.started && r.stopped &&
#if WPSS_VERSION >= 10
        g.negotiated() &&
#if WPSS_VERSION >= 11
        g.ipcrtr && ch.success() &&
#endif
#endif
        s.ready && !s.fault && gpuReady()));
#else
    auto r=exercise(radio);
    printf(WPSS_LOG "phase=%u stopped=%u restored=%u off=%u gpu=%u\n",
           unsigned(r.phase),unsigned(r.stopped),unsigned(r.restored),unsigned(r.off),unsigned(gpuReady()));
#endif
}
}

namespace {
static void worker(void *, wait_result_t) {
    auto *match=IOService::resourceMatching("IOBSD");
    auto *service=match ? IOService::waitForMatchingService(match,60000000000ULL) : nullptr;
    OSSafeReleaseNULL(match);
    if (service) {
        service->release();
        t733::runPasTest();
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

#endif // T733_ATH_QUERIES

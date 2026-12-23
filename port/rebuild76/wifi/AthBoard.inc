// Included in Pas.cpp inside t733, instead of the one-shot diagnostic and
// startup registration. All firmware and mapping state must survive on failure.
namespace ath {
namespace {
// This observer belongs to the opt-in board for the lifetime of the boot.
// PagingOff precedes proc_shutdown and unmount. Neither the notification
// nor a late power-off/restart message may block on driver threads.
static IONotifier *shutdownInterest;
static void notifyShutdown(unsigned event){
    const auto radio=t733_radio_request();
    unsigned quiet=1;
#ifdef T733_PEN_SUPPLY
    t733_pen_request_stop();
    quiet=t733_pen_quiet();
#endif
    printf("T733 shutdown: event=%u radio=%u pen_quiet=%u\n",event,unsigned(radio),quiet);
}
static IOReturn shutdownMessage(void *,void *,UInt32 type,IOService *,void *,vm_size_t){
    unsigned event;
    switch(type){
    case kIOMessageSystemPagingOff:event=1;break;
    case kIOMessageSystemWillPowerOff:event=2;break;
    case kIOMessageSystemWillRestart:event=3;break;
    default:return kIOReturnUnsupported;
    }
    if(get_system_inshutdown())notifyShutdown(event);
    return kIOReturnSuccess;
}
static bool processor;
bool processorUp(){return __atomic_load_n(&processor,__ATOMIC_ACQUIRE);}
bool ready(){return processorUp() && gpuReady() && t733_dma_ready();}
bool polling(){return false;}
struct BoardRadio:Radio {
    RscIO io{};
#ifdef T733_AMP_INFO
    bool observeAmp=false, readSe1=false, ampReleased=true;
    void ampSnapshot(unsigned stage)const{
        if(!observeAmp || t733_radio_requested() || !t733_radio_owned() ||
           !t733_wlan_runtime_open() || get_system_inshutdown())return;
        t733_amp_pins(stage);
        t733_amp_clock(stage);
    }
#endif
#ifdef T733_ADSP_INFO
    bool readLpi=false, lpiReleased=true, smemReleased=true;
    sensors::image::Preparation adsp{};
    sensors::Publication edge{};
    sensors::lpi::Proxy adspPower{};
    sensors::runtime::Session dsp{};
    bool deferBt=false, serialOk=false, btBaseline=false;
#endif
#ifdef T733_BT_INFO
    bool observeBt=false, readBtVotes=false, controlBt=false, btReleased=true, versionBt=false;
    bluetooth::supply::VersionSupply bt{};
    bool btSnapshot(unsigned stage)const{
        return observeBt && t733_radio_owned() && !get_system_inshutdown() &&
               t733_bt_observe(stage);
    }
#endif
#ifdef T733_PEN_SUPPLY
    pen::Rail digitizer{};
#endif
#ifdef T733_ADSP_INFO
    bool adspCapabilities(bool launch){
        // Query 7 is used by the WCNSS remoteproc driver, not by the
        // T733 pil-tz driver. Compare to the already running PAS 6 owner.
        // No state change, authentication request or new processor start.
        constexpr unsigned ops[]={1,2,5,6,7};
        unsigned called=0, available=0, resumes=0, retries=0, queried=0, supported=0;
        int transport=0;
        const auto take=[&](const scmcall::Result &r){
            resumes+=r.resumes;
            retries+=r.retries;
            pending=r.pending();
            transport=r.transport;
            return !transport && r.value==1;
        };
        for(auto op:ops){
            if(pending || !sensors::lpi::active(digitizer))break;
            called|=1u<<op;
            if(take(scm(0xc2000601,1,0x02000200|op,0,0)))available|=1u<<op;
            if(transport)break;
        }
        unsigned adspClass=0, wlanClass=0;
        const auto classify=[&](unsigned id){
            const auto r=scm(0x42000207,1,id,0,0);
            take(r);
            if(r.transport)return 4u;
            return !r.value?1u:r.value==1?2u:r.value>0?3u:5u;
        };
        if(!transport && (available&128) && sensors::lpi::active(digitizer)){
            queried=1;
            adspClass=classify(1);
            supported=adspClass==2 || adspClass==3;
            if(!transport && processorUp() && sensors::lpi::active(digitizer))
                wlanClass=classify(6);
        }
        printf("T733 ADSP support calls=%x available=%x queried=%u supported=%u transport=%d pending=%u resumes=%u busy=%u\n",
               called,available,queried,supported,transport,unsigned(pending),resumes,retries);
        printf("T733 ADSP query adsp=%u wpss=%u active=%u\n",adspClass,wlanClass,unsigned(processorUp()));
        // On this board the running PAS 6 and PAS 1 both return zero to
        // the optional query (WPSS75). A negative or divergent answer is
        // not that observation. The PIL operations enforce authorization.
        return !transport && !pending && available==0xe6 && queried && wlanClass && processorUp() &&
               (!launch || (adspClass==1 && wlanClass==1));
    }
    void finishAdsp(){
        auto &p=adspPower;
        const bool released=dsp.finish(scm);
        pending=dsp.pending;
        if(released)lpiReleased=p.finish(io,digitizer);
        else lpiReleased=p.safe=false;
        p.report();
    }
    void advanceAdsp(bool ending){
        if(dsp.running() && !dsp.advance(ending))finishAdsp();
    }
    void drainAdsp(){
        while(dsp.running()){
            advanceAdsp(true);
            if(dsp.running())IOSleep(1);
        }
    }
    template<class Authorized> void adspCycle(Authorized authorized){
        unsigned option=0;
        if(!PE_parse_boot_argn("t733-adsp-info",&option,sizeof(option)) || option<5 || option>16 || pending ||
           !edge.notified || !edge.confirmed || !edge.released || !rails::expected(dbValues) ||
           power.slot!=1 || !sensors::lpi::active(digitizer) || !adspPower.available(io))return;
        if(!adspCapabilities(option>=6)){
            if(pending)lpiReleased=false;
            return;
        }
        auto &p=adspPower;
        if(!p.aop.bind(aop.regs(),ipc.regs()+3))return;
        p.rc=p.acquire(io,digitizer);
        p.exercised=!p.rc;
        if(option>=6 && p.exercised && p.clock==3 && p.touched==3 && p.raised==3 &&
           p.checks==3 && !p.invalid && p.aop.issued==1 && p.aop.consumed==1 && !p.aop.slow){
            lpiReleased=false;
            const auto active=[&](){
                return !pending && authorized() && sensors::lpi::active(digitizer) &&
                       p.available(io) && p.aop.idle();
            };
            dsp.begin(scm,active,{smem.bytes(),lock.regs(),ipc.regs()+3},adsp,edge,option);
            if(dsp.running())return;
        }
        finishAdsp();
    }
#endif
    bool valid(){
        if(!t733_wlan_runtime_open() || t733_radio_requested() || !Radio::valid())return false;
        io.r=rsc.regs();
        IOSleep(200);
#ifdef T733_AMP_INFO
        unsigned ampMode=0;
        observeAmp=PE_parse_boot_argn("t733-amp-info",&ampMode,sizeof(ampMode)) &&
                   ampMode>=1 && ampMode<=3;
        readSe1=observeAmp && ampMode>=2;
        ampSnapshot(0);
#endif
#ifdef T733_BT_INFO
        unsigned requested=0;
        observeBt=PE_parse_boot_argn("t733-bt-info",&requested,sizeof(requested)) &&
                  (requested>=1 && requested<=11) &&
                  !t733_radio_requested() && t733_wlan_runtime_open();
        btSnapshot(0);
        if(observeBt && requested>=2 && t733_radio_owned() && !t733_radio_requested())
            readBtVotes=bluetooth::resources(db.bytes(),0x20000) && requested>=3;
        controlBt=readBtVotes && requested==6;
        versionBt=readBtVotes && requested>=7;
#endif
#ifdef T733_ADSP_INFO
        // Borrow the live uncached mappings. A match permits the later
        // read of the two AP requests. Publication has separate guards.
        if(t733_radio_owned() && !t733_radio_requested() && t733_wlan_runtime_open()){
            const bool idleAdsp=t733_adsp_observe(smemBase,smem.bytes(),kSmemBytes);
            const bool mapped=t733_adsp_resources(db.bytes(),0x20000);
            readLpi=idleAdsp && mapped;
        }
#endif
#ifdef T733_PEN_SUPPLY
        if(!gpuReady() || !t733_radio_owned() || t733_radio_requested())return false;
        if(!digitizer.acquire(db.bytes(),io))return false;
#endif
        return gpuReady() && !t733_radio_requested() && t733_wlan_runtime_open();
    }
    bool idle(){
        return !t733_radio_requested() && t733_wlan_runtime_open() && Radio::idle();
    }
    bool start(){
        return !t733_radio_requested() && t733_wlan_runtime_open() && Radio::start();
    }
    bool stop(){
        if(!Radio::stop())return false;
        __atomic_store_n(&processor,false,__ATOMIC_RELEASE);
        return true;
    }
};
struct ContextBus {
    const Lease &lease;
    bool owned()const{
        return t733_radio_owned() && lease.mapping && !(reinterpret_cast<uintptr_t>(lease.mapping)&4095) &&
               lease.physical==0x15000000 && lease.length==0x100000 &&
               lease.ownsContext && lease.ownsContext();
    }
    uint32_t read(unsigned off)const{
        auto v=*reinterpret_cast<volatile uint32_t *>(lease.mapping+off);
        glink::fence();
        return v;
    }
    uint64_t read64(unsigned off)const{
        auto v=*reinterpret_cast<volatile uint64_t *>(lease.mapping+off);
        glink::fence();
        return v;
    }
    void write(unsigned off,uint32_t value){
        glink::fence();
        *reinterpret_cast<volatile uint32_t *>(lease.mapping+off)=value;
        glink::fence();
    }
    void write64(unsigned off,uint64_t value){
        glink::fence();
        *reinterpret_cast<volatile uint64_t *>(lease.mapping+off)=value;
        glink::fence();
    }
    void delayUs(){IODelay(1);}
};
struct Session {
    Lease lease;
    ContextBus bus{lease};
    ColdBank bank{};
    WlanContext context{};
    BoardRadio dev{};
    glink::AthRunner runner{};
    uint64_t root=0;
    explicit Session(const Lease &l):lease(l){}
    bool setup(){
        unsigned any=0;
        for(auto b:lease.mac)any|=b;
        return any && !(lease.mac[0]&1) && !lease.antenna && lease.authorized &&
               !t733_registry_identity(lease.mac) && lease.authorized() && prepareMapping();
    }
    bool prepareMapping(){
        if(!t733_dma_prepare() || !lease.authorized())return false;
        if(!bank.prepare(bus)){
            printf(WPSS_LOG "bank init failed step=%u detail=%u\n",bank.step,bank.diff);
            return false;
        }
        return lease.authorized() && bank.retired(bus) && context.available(bus);
    }
    bool detachVerified(){
        if(!root){t733_dma_discard_inactive();return bank.retired(bus);}
        return context.detach(bus,root,!processorUp() && !dev.pending) && bank.retired(bus);
    }
#ifdef T733_PEN_SUPPLY
    bool inactive(){
        // Only after setup, before any call that can acquire WPSS power.
        // A failed capability probe may itself have an interrupted SCM.
        if(!dev.linkVerified || dev.pending || processorUp() || root || runner.channel ||
           t733_driver_status().phase!=T733_UNUSED || !t733_pen_quiet() ||
           !t733_pen_handoff_ok() || !dev.Radio::idle() ||
           !bank.retired(bus) || !context.available(bus))return false;
        t733_dma_discard_inactive();
        return t733_dma_empty() && bank.retired(bus) && context.available(bus) &&
               dev.Radio::idle() && !dev.pending && t733_radio_owned();
    }
    bool noHost(){
        const auto status=t733_driver_status();
        const bool never=status.phase==T733_UNUSED && !status.requested && !status.error &&
                         !status.launchFailed && !status.irqStopped;
        const bool refused=status.phase==T733_RETURNED && status.launchFailed && status.error &&
                           status.error==runner.error && status.requested && !status.irqStopped;
        const bool idle=runner.state==glink::RunState::NotStarted && !runner.error;
        const bool rejected=runner.state==glink::RunState::Failed && runner.error;
        if(!(never || refused) || !(idle || rejected) || runner.channel || runner.began ||
           status.channels || status.stations || dev.pending || processorUp() ||
           !gpuReady() || !t733_pen_quiet() || !t733_pen_handoff_ok() ||
           !dev.linkVerified || !t733_radio_owned() || !t733_irq_unused())return false;
        if(root){
            if(!t733_dma_stopped(root) || !context.detached(bus,root))return false;
        }else if(!t733_dma_empty() || !context.available(bus))return false;
        return bank.retired(bus) && !processorUp() && !dev.pending && t733_irq_unused() &&
               !t733_dma_ready() && t733_radio_owned();
    }
#endif
    void report(const Result &result){
        if(result.claimed && !result.pas.started)t733_dma_discard_inactive();
#ifdef T733_BT_INFO
        // Observe verified release only. This cannot influence the result.
        if(result.returnReady && result.pas.started)dev.btSnapshot(2);
#endif
        if(result.beforePower)
            printf(WPSS_LOG "inactive=%u pending=%u processor=%u dma_empty=%u\n",
                   unsigned(result.returnReady),unsigned(dev.pending),
                   unsigned(processorUp()),unsigned(t733_dma_empty()));
        if(result.beforeDriver){
            const auto status=t733_driver_status();
            printf(WPSS_LOG "no_host=%u launch_failed=%u irq_unused=%u pending=%u processor=%u armed=%u dma_off=%u\n",
                unsigned(result.returnReady),unsigned(status.launchFailed),unsigned(t733_irq_unused()),
                unsigned(dev.pending),unsigned(processorUp()),unsigned(root!=0),
                unsigned(root?t733_dma_stopped(root):t733_dma_empty()));
        }
        printf(WPSS_LOG "pas_init=%u started=%u safe=%u runner=%d\n",
               result.pas.init,result.pas.started,result.pas.safe,runner.error);
        printf(WPSS_LOG "drain=%u pas=%u rails=%u off=%u detach=%u clean=%u\n",
               unsigned(result.quiescent),result.pas.stopped,result.pas.cycle.restored,
               result.pas.off,unsigned(result.routeOff),unsigned(result.clean));
        printf(WPSS_LOG "return_ready=%u\n",unsigned(result.returnReady));
    }
    bool supply(){
        CprTable table{};
        auto read=[&](unsigned off){
            const auto v=dev.tcs.regs()[off/4];
            glink::fence();
            return v;
        };
        // Exact read-only WPSS20 evidence. No software CPR votes.
        return table.inspect(read,CprTable::span,0x40100) && table.stable &&
               table.hits==2 && table.peak==1012 && table.offset==836 && table.ties==1;
    }
    bool negotiate(glink::Io &io){
        for(unsigned i=0;i<200;i++){
            IOSleep(dev.samples.ready?8:20);
            WpssState s{};
            const auto rc=wpssInspect(dev.smem.bytes(),kSmemBytes,s);
            dev.samples.accept(rc,s);
            if(dev.samples.fault || !gpuReady() || t733_radio_requested())return false;
            if(rc==SmemResult::Changing)continue;
            if(dev.link.sent && (rc!=SmemResult::Ok || !s.peer.ready()))return false;
            if(!dev.samples.ready)continue;
            if(dev.link.poll(io,dev.baseline,s)==glink::Action::Stop)
                return dev.link.negotiated() && dev.link.ipcrtr && dev.link.selected==1;
        }
        return false;
    }
    void serve(){
        __atomic_store_n(&processor,true,__ATOMIC_RELEASE);
        glink::Io io{dev.smem.bytes(),dev.ipc.regs()+3};
        printf(WPSS_LOG "processor=1\n");
        if(!negotiate(io) || !supply() || !lease.authorized() || t733_radio_requested())return;
        printf(WPSS_LOG "link_ready=1\n");
        if(!bank.retired(bus) || !context.available(bus))return;
        root=t733_dma_arm();
        if(!root)return;
        const auto verified=context.attach(bus,root);
        if(verified!=root || !context.healthy(bus) ||
           !t733_dma_publish(verified) || !ready())return;
        printf(WPSS_LOG "mapped=1\n");
        t733_ath_profile profile{wpss_regdb,wpss_bdf,24278,59900,0,processorUp,
                                 t733_driver_ending,t733_dma_ready,polling,{}};
        memcpy(profile.address,lease.mac,6);
        if(t733_ath_publish(&profile))return;
        auto *storage=IOMalloc(sizeof(glink::AthProvision));
        if(!storage)return;
        auto *client=new(storage) glink::AthProvision(wpss_regdb,24278,wpss_bdf,59900,ready);
        if(!lease.authorized() || runner.begin(dev.channel,*client,dev.link,lx_os_nanoseconds()))return;
        printf(WPSS_LOG "driver=1\n");
        unsigned lastPhase=~0u;
        uint64_t stable=runner.began,lastCheck=runner.began;
        while(true){
            // A failed notification registration must not strand an active
            // radio. Continue to poll GLINK until the existing drain ends.
            if(!shutdownInterest && !t733_radio_requested() && get_system_inshutdown())
                notifyShutdown(0);
#ifdef T733_PEN_SUPPLY
            // Only this worker owns DRV2 TCS1. If HID matching or the IRQ
            // thread fails, release its supply without stopping the radio.
            if(!dev.digitizer.finished && t733_pen_quiet()
#ifdef T733_ADSP_INFO
               && dev.lpiReleased
#endif
#ifdef T733_BT_INFO
               && !dev.bt.pending()
#endif
              )
                (void)dev.digitizer.release(dev.io);
#endif
            WpssState s{};
            auto rc=wpssInspect(dev.smem.bytes(),kSmemBytes,s);
            auto now=lx_os_nanoseconds();
            if(!ready() || now<stable || !context.active(bus) ||
               (now-lastCheck>=glink::AthRunner::second && !context.healthy(bus))){
                // Block new DMA mappings immediately. A stop request alone
                // does not mean the workers or the device are quiescent.
                (void)t733_regs_revoke();
                t733_dma_stop();
                runner.fail(EIO);
                return;
            }
            if(now-lastCheck>=glink::AthRunner::second)lastCheck=now;
            if(rc==SmemResult::Changing){
                if(now-stable>glink::AthRunner::second){runner.fail(ETIMEDOUT);return;}
                IOSleep(1);
                continue;
            }
            if(rc!=SmemResult::Ok){runner.fail(EPROTO);return;}
            stable=now;
            auto before=runner.state;
            auto state=runner.poll(io,dev.baseline,s,dev.link,now);
            const auto phase=unsigned(t733_driver_status().phase);
            if(phase!=lastPhase || state!=before){
                lastPhase=phase;
                auto stats=t733_ath_diagnostics();
                printf(WPSS_LOG "step=%u warnings=%u errors=%u unknown=%u closed=%u early=%u wire=%u pending=%u\n",
                       stats.first_step,unsigned(stats.count[T733_ATH_WARN]),unsigned(stats.count[T733_ATH_ERROR]),
                       unsigned(stats.count[T733_ATH_MMIO_UNKNOWN]),unsigned(stats.count[T733_ATH_MMIO_CLOSED]),
                       unsigned(stats.count[T733_ATH_MMIO_EARLY]),unsigned(client->phase),unsigned(client->msg!=0));
                printf(WPSS_LOG "phase=%u normal=%u off=%u bus=%u fail=%u irq=%u denied=%u\n",
                       phase,unsigned(stats.count[T733_ATH_MODE_NORMAL_REQUEST]),
                       unsigned(stats.count[T733_ATH_MODE_OFF_REQUEST]),unsigned(stats.count[T733_ATH_BUS_STARTED]),
                       unsigned(stats.count[T733_ATH_DRIVER_FAILED]),unsigned(stats.count[T733_ATH_IRQ_FAILED]),
                       unsigned(stats.count[T733_ATH_MMIO_DENIED]));
            }
            if(state!=before){
                auto report=t733_driver_status();
                printf(WPSS_LOG "state=%u channels=%u stations=%u error=%d\n",
                       unsigned(state),report.channels,report.stations,runner.error);
#ifdef T733_BT_INFO
                if(state==glink::RunState::Serving && report.channels && !runner.error &&
                   !t733_radio_requested()){
#ifdef T733_AMP_INFO
                    dev.ampSnapshot(1);
                    if(dev.readSe1 && !dev.pending && ready() && lease.authorized() && supply() &&
                       t733_radio_owned() && t733_wlan_runtime_open() && !t733_radio_requested() &&
                       !get_system_inshutdown()){
                        dev.readSe1=false;
                        dev.ampReleased=t733_amp_controller();
                        if(!dev.ampReleased){
                            dev.readBtVotes=dev.observeBt=false;
                            dev.controlBt=dev.versionBt=false;
                        }
                    }
#endif
                    const bool serial=dev.btSnapshot(1);
                    dev.btReleased=t733_bt_se7_released();
                    if(dev.readBtVotes && !t733_radio_requested() && !get_system_inshutdown()){
                        dev.readBtVotes=false;
                        const bool baseline=bluetooth::supply::observe(dev.io,dev.digitizer);
#ifdef T733_ADSP_INFO
                        if(dev.readLpi && baseline && serial && dev.btReleased &&
                           lease.authorized() && supply()){
                            dev.readLpi=false;
                            bool zero=false;
                            dev.lpiReleased=sensors::lpi::observe(dev.io,dev.digitizer,zero);
                            if(dev.lpiReleased && dev.adsp.inspect(dev.smem.bytes(),dev.aop.regs()) &&
                               zero && dev.linkVerified && ready() && lease.authorized() && supply() &&
                               sensors::lpi::active(dev.digitizer) && sensors::lpi::idle(dev.io) &&
                               sensors::image::mailboxIdle(dev.aop.regs())){
                                auto &e=dev.edge;
                                const auto rc=sensors::t733_adsp_publish(
                                    {dev.smem.bytes(),dev.lock.regs(),dev.ipc.regs()+3},&dev.adsp.plan,&e);
                                dev.smemReleased=e.released;
                                printf("T733 ADSP edge rc=%u locked=%u committed=%u verified=%u released=%u notified=%u bytes=%u published=%u kernels=%u\n",
                                       unsigned(rc),e.acquired,e.committed,e.confirmed,unsigned(e.released),
                                       e.notified,e.observed,e.published,e.kernels);
                                if(!rc && ready() && lease.authorized() && supply()){
                                    dev.adspCycle([&](){return ready() && lease.authorized() &&
                                                              t733_wlan_runtime_open();});
                                }
                            }
                            if(dev.dsp.running()){
                                dev.serialOk=serial;
                                dev.btBaseline=baseline;
                                dev.deferBt=dev.versionBt && dev.btReleased && serial && baseline;
                                dev.controlBt=dev.versionBt=false;
                            }else if(!dev.lpiReleased){
                                dev.controlBt=dev.versionBt=false;
                            }
                        }
#endif
                        if(dev.controlBt){
                            dev.controlBt=false;
                            bluetooth::supply::IoSupply supply{};
                            dev.btReleased=supply.execute(dev.io,serial,baseline) && dev.btReleased;
                        }else if(dev.versionBt){
                            dev.versionBt=false;
                            dev.bt.portReleased=dev.btReleased;
                            dev.bt.start(dev.io,serial,baseline && supply());
                            dev.btReleased=dev.bt.safe();
                        }
                    }
                }
#endif
            }
#ifdef T733_ADSP_INFO
            if(dev.dsp.running()){
                const bool ending=state!=glink::RunState::Serving || runner.error ||
                                  t733_radio_requested() || t733_pen_quiet() ||
                                  get_system_inshutdown() || !lease.authorized();
                dev.advanceAdsp(ending);
#ifdef T733_AMP_INFO
                if(!ending && !dev.dsp.running() && dev.lpiReleased && !dev.pending)
                    dev.ampSnapshot(2);
#endif
#ifdef T733_BT_INFO
                if(!dev.dsp.running() && dev.deferBt){
                    dev.deferBt=false;
                    dev.btReleased=dev.btReleased && t733_bt_se7_released();
                    if(!ending && dev.lpiReleased && !dev.pending && ready() &&
                       sensors::lpi::active(dev.digitizer) && lease.authorized() &&
                       dev.btReleased && supply()){
                        dev.bt.portReleased=dev.btReleased;
                        dev.bt.start(dev.io,dev.serialOk,dev.btBaseline && bluetooth::supply::idle(dev.io));
                        dev.btReleased=dev.bt.safe();
                    }
                }
#endif
            }
#endif
#ifdef T733_BT_INFO
            if(dev.bt.pending()){
                dev.bt.advance(dev.io,state==glink::RunState::Serving && !runner.error &&
                               !t733_pen_quiet() && lease.authorized() && supply());
                dev.btReleased=dev.bt.safe();
            }
#endif
            if(state==glink::RunState::Returned || state==glink::RunState::Failed)return;
            IOSleep(state==glink::RunState::Serving && !s.queuedRx?10:1);
        }
    }
};
}
bool runBoard(const Lease &lease){
    static unsigned called;
    if(__atomic_exchange_n(&called,1u,__ATOMIC_ACQ_REL))return false;
    auto *mem=IOMalloc(sizeof(Session));
    if(!mem)return false;
    auto *session=new(mem) Session(lease);
    return cycle(session->dev,session->dev.io,*session).clean;
}

#include "WlanLaunch.inc"

extern "C" void t733_wlan_run(void){
    static unsigned entered;
    if(__atomic_exchange_n(&entered,1u,__ATOMIC_ACQ_REL))return;
    if(!t733_wlan_runtime_open())return;
    auto *match=IOService::resourceMatching("IOBSD");
    auto *service=match?IOService::waitForMatchingService(match,60000000000ULL):nullptr;
    OSSafeReleaseNULL(match);
    if(!service){
        printf(WPSS_LOG "IOBSD unavailable\n");
        return;
    }
    service->release();
    if(!t733_wlan_runtime_open())return;
    shutdownInterest=registerPrioritySleepWakeInterest(shutdownMessage,nullptr);
    printf("T733 shutdown: registered=%u\n",unsigned(shutdownInterest!=nullptr));
    const unsigned reason=launchWlan();
    printf(WPSS_LOG "worker result=%u\n",reason);
}
}
}

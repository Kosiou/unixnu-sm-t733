// SPDX-License-Identifier: BSD-2-Clause-Patent
// One boot-scoped, platform-authenticated PAS 1 session. The borrower
// retains power and metadata until the secure monitor releases the image.
#pragma once
#include "AdspPrepare.h"
#include "AdspPower.h"
#include "AdspLink.h"
#include "AdspRouter.h"

namespace t733::sensors::runtime {
struct Loader {
    image::Image layout {};
    image::Metadata mdt {};
    unsigned segments = 0, copied = 0, cleared = 0;
    bool mapped = false, closed = false;

    bool prepare()
    {
        using namespace image;
        if (t733_adsp_layout(&layout) || pmap_has_managed_page(atop_64(base), atop_64(base+span-1)))
            return false;
        return !mdt.create() && mdt.physical && mdt.prepared;
    }

    template<class Active> bool load(Active active)
    {
        using namespace image;
        // Validate *all* extents before the first store. Do not map until
        // PAS has accepted both MDT and the exact stock relocation span.
        if (mapped || segments || !active() || !mdt.prepared ||
            pmap_has_managed_page(atop_64(base), atop_64(base+span-1))) return false;
        unsigned end = 0, source = metadata, zeros = 0;
        for (const auto &s : layout.segments) {
            if (s.offset < end || s.offset >= span || !s.length || s.length > span - s.offset ||
                s.initialized > s.length || s.source != source || s.initialized > packedBytes - source)
                return false;
            end = s.offset + s.length;
            source += s.initialized;
            zeros += s.length - s.initialized;
        }
        if (end != span || source != packedBytes || zeros != zeroBytes) return false;
        auto *memory = IODeviceMemory::withRange(base, span);
        if (!memory) return false;
        auto *map = memory->map(kIOMapAnywhere | kIOMapWriteCombineCache);
        memory->release();
        if (!map) return false;
        auto *b = reinterpret_cast<uint8_t *>(map->getVirtualAddress());
        mapped = b && !(uintptr_t(b) & 4095) && map->getLength() == span &&
                 map->getPhysicalAddress() == base;
        if (mapped) {
            for (const auto &s : layout.segments) {
                if (!active()) break;
                const unsigned z = s.length - s.initialized;
                if (s.initialized) memcpy(b+s.offset, t733_adsp_stock+s.source, s.initialized);
                if (z) memset(b+s.offset+s.initialized, 0, z);
                ++segments;
                copied += s.initialized;
                cleared += z;
            }
        }
        __asm__ volatile("dsb sy" ::: "memory");
        // No alias or dereference of any PIL byte across authentication.
        map->release();
        return mapped && segments == segmentCount && copied == dataBytes &&
               cleared == zeroBytes && active();
    }
};

struct Session {
    enum class Phase { Idle, WaitReady, WaitAck, Complete, Retained };
    static constexpr uint64_t ms = 1000000;
    Loader imageState {};
    Endpoint endpoint {};
    AdspLink glink {};
    AdspRouter router {};
    uint64_t readyAt = 0;
    unsigned mode = 0;
    Peer last {};
    Phase phase = Phase::Idle;
    unsigned calls = 0, completed = 0, step = 0, samples = 0, changing = 0, bad = 0;
    unsigned observable = 0, bits = 0, consecutive = 0, pendingMax = 0, faults = 0;
    unsigned requested = 0, cleared = 0, readinessMs = 0, stopMs = 0;
    uint64_t began = 0, stopping = 0, first = 0, loaded = 0, startAuth = 0;
    int failure = 0;
    bool pending = false, prepared = false, ready = false, released = true;

    bool running() const { return phase == Phase::WaitReady || phase == Phase::WaitAck; }
    void error(int rc) { if (!failure) failure = rc; }

    template<class Invoke> bool call(Invoke invoke, unsigned op)
    {
        if (pending || op > 6 || (calls & (1u << op)) || !t733_radio_owned()) return false;
        uint64_t x3 = 0, x4 = 0;
        unsigned info = 1;
        switch (op) {
            case 1:
                if (calls || !prepared) return false;
                info = 0x82;
                x3 = imageState.mdt.physical;
                break;
            case 2:
                if (completed != 2) return false;
                info = 3;
                x3 = image::base;
                x4 = image::span;
                break;
            case 5:
                if (completed != 6 || imageState.segments != image::segmentCount ||
                    imageState.copied != image::dataBytes || imageState.cleared != image::zeroBytes)
                    return false;
                break;
            case 6:
                if (!(completed & 2)) return false;
                break;
            default: return false;
        }
        calls |= 1u << op;
        printf("T733 ADSP begin op=%u\n", op);
        const auto r = invoke(0x42000200u | op, info, 1, x3, x4);
        pending = r.pending();
        if (r.success()) completed |= 1u << op;
        printf("T733 ADSP pas op=%u transport=%d rc=%d pending=%u resumes=%u busy=%u\n",
               op, r.transport, r.value, unsigned(pending), r.resumes, r.retries);
        return r.success();
    }

    template<class Invoke, class Active>
    void begin(Invoke invoke, Active active, AdspBus bus, const image::Preparation &pre,
               const Publication &publication, unsigned option)
    {
        if (step || phase != Phase::Idle || option < 6 || option > 16) return;
        mode = option;
        released = false;
        first = lx_os_nanoseconds();
        step = 1;
        if (!first || !active() || !endpoint.attach(bus, pre.plan, publication)) return error(-16);
        step = 2;
        prepared = imageState.prepare();
        if (!prepared || !active() || !endpoint.idle()) return error(-12);
        step = 3;
        if (!call(invoke, 1)) return error(-1);
        step = 4;
        if (!active() || !endpoint.idle() || !call(invoke, 2)) return error(-2);
        step = 5;
        loaded = lx_os_nanoseconds();
        if (!endpoint.idle() || !imageState.load(active)) return error(-5);
        step = 6;
        startAuth = lx_os_nanoseconds();
        if (!active() || !endpoint.idle() || !call(invoke, 5)) return error(-6);
        began = lx_os_nanoseconds();
        step = 7;
        phase = Phase::WaitReady;
    }

    // The radio owner calls this once per serving iteration. Do not block
    // WLAN on readiness or on the DSP's response to a stop request.
    bool advance(bool ending)
    {
        if (!running()) return false;
        const uint64_t now = lx_os_nanoseconds();
        const bool validClock = began && now >= began && now >= stopping && now >= readyAt;
        Peer peer {};
        PipeView pipe {};
        ++samples;
        const Observation obs = endpoint.poll(peer, mode >= 7 ? &pipe : nullptr);
        const bool valid = obs == Observation::Ok;
        if (obs == Observation::Changing) ++changing;
        else if (!valid) {
            ++bad;
            faults |= 1u << unsigned(obs);
        }
        if (valid) {
            last = peer;
            if (peer.inbound) observable |= 1;
            if (peer.kernels == 3) observable |= 2;
            if (peer.rx) observable |= 4;
            if (peer.pending > pendingMax) pendingMax = peer.pending;
            bits |= peer.bits;
        }
        if (phase == Phase::WaitReady) {
            if (valid && peer.kernels == 3 && (peer.bits & 2) && !(peer.bits & 0x89)) ++consecutive;
            else consecutive = 0;
            if (!ready && consecutive >= 2 && validClock) {
                ready = true;
                readyAt = now;
                readinessMs = unsigned((now - began) / ms);
            }
            if (bits & 1) error(-71);
            if (bits & 0x88) error(-72); // no stale stop or shutdown acknowledgement
            // Keep the original readiness deadline. Only a negotiated,
            // routed session can extend its metadata observation window.
            const bool extended = mode >= 11 && ready && readinessMs < 8000 &&
                                  router.directory.bound && router.delivered && !router.pendingAck;
            if (!validClock || (extended ? now - readyAt >= 20000*ms : now - began >= 8000*ms) ||
                samples >= 9000) error(-60);
            if (ending) error(-4);
            if (!failure && (!ready || consecutive < 2)) return true;
            if (!failure && mode >= 7) {
                if (t733_radio_requested() || get_system_inshutdown()) error(-4);
                else if (!router.bound && !glink.inspect(endpoint, pipe)) error(-78);
                else if (glink.negotiated() && (glink.flags & 1)) {
                    if (mode == 7) {
                        if (now - readyAt < 120*ms) return true;
                    } else if (!router.bound && !router.attach(glink, mode)) error(-80);
                    else if (router.exchange(endpoint, pipe, unsigned((now - readyAt)/ms))) return true;
                    else if (router.rc || !router.finished) error(-81);
                } else if (now - readyAt < 1500*ms) return true;
                else if (!glink.negotiated()) error(-79);
                else if (mode >= 8) error(-82);
            }
            step = 8;
            if ((bits & 0x89) || !endpoint.requestStop()) {
                error(-73);
                if (endpoint.stop) cleared = endpoint.clearStop();
                return false;
            }
            requested = 1;
            stopping = lx_os_nanoseconds();
            phase = Phase::WaitAck;
            return true;
        }
        if (validClock) stopMs = unsigned((now - stopping) / ms);
        if (!endpoint.response && validClock && now - stopping < 1000*ms && samples < 10240)
            return true;
        if (!endpoint.response) error(-74);
        if (bits & 1) error(-71);
        // As in the vendor stop path, clear the AP request even on timeout.
        // The authenticated PAS shutdown below is the release authority.
        cleared = endpoint.clearStop();
        if (!cleared) error(-75);
        step = 9;
        return false;
    }

    template<class Invoke> bool finish(Invoke invoke)
    {
        if (!step || phase == Phase::Complete || phase == Phase::Retained) return released;
        if ((completed & 2) && !pending && !call(invoke, 6)) error(-76);
        released = !pending && (!(completed & 2) || (completed & 64));
        if (released) {
            imageState.closed = imageState.mdt.close();
            if (!imageState.closed) error(-77);
        }
        phase = released ? Phase::Complete : Phase::Retained;
        printf("T733 ADSP image_load step=%u prepared=%u mapped=%u segments=%u copied=%u zero=%u closed=%u\n",
               step, unsigned(prepared), unsigned(imageState.mapped), imageState.segments,
               imageState.copied, imageState.cleared, unsigned(imageState.closed));
        printf("T733 ADSP peer samples=%u changing=%u bad=%u seen=%x bits=%x rx=%u queued=%u feature=%u restarts=%u\n",
               samples, changing, bad, observable, bits, last.rx, pendingMax,
               endpoint.negotiated ? endpoint.feature : 0, endpoint.restarts);
        const auto elapsed = [](uint64_t a, uint64_t b) {
            return a && b >= a ? unsigned((b - a) / ms) : 0u;
        };
        printf("T733 ADSP timing init=%u load=%u auth=%u faults=%x\n",
               elapsed(first, loaded), elapsed(loaded, startAuth), elapsed(startAuth, began), faults);
        if (mode >= 7) {
            const auto &g = glink;
            printf("T733 ADSP glink rc=%d polls=%u changing=%u size=%u peak=%u cmd=%u version=%u features=%x chosen=%x\n",
                   g.rc, g.polls, g.changed, g.rxBytes, g.peak, g.first, g.version, g.features, g.selected);
            printf("T733 ADSP channels sent=%u ack=%u drained=%u kicks=%u tx=%u rx=%u opens=%u kinds=%x next=%u\n",
                   g.sent, g.ack, g.drained, g.kicks, g.head, g.tail, g.opens, g.flags, g.next);
        }
        if (mode >= 8) {
            const auto &r = router;
            const auto &d = r.directory;
            const auto s = d.services();
            printf("T733 ADSP route rc=%d step=%u bound=%u polls=%u changes=%u count=%u skipped=%u kicks=%u last=%u peak=%u\n",
                   r.rc, r.step, r.bound, r.polls, r.changed, r.count, r.skipped, r.kicks, r.last, r.peak);
            printf("T733 ADSP port accepted=%u opened=%u offered=%u remote=%u request=%u grant=%u grants=%u reject=%u notify=%u\n",
                   r.accepting, r.opened, r.offered, r.remoteOffers, r.requested, r.granted, r.grants,
                   r.rejected, r.notifications);
            printf("T733 ADSP hello sent=%u delivered=%u received=%u hello=%u version=%u type=%u length=%u confirm=%u\n",
                   r.helloSent, r.delivered, r.received, d.hellos, d.version, d.kind, d.length, d.confirms);
            printf("T733 ADSP directory announced=%u active=%u duplicates=%u removed=%u missing=%u kinds=%x ssc=%u major=%u\n",
                   d.announced, d.active, d.duplicates, d.removed, d.unknownDeletes, s.mask, s.ssc, s.major);
            printf("T733 ADSP close sent=%u ack=%u peer=%u quiet=%u done=%u start=%u elapsed=%u\n",
                   r.closing, r.closed, r.remoteClose, r.quiet, unsigned(r.finished), r.closingMs, r.settled);
            if (mode >= 9) {
                auto &c = router.directory.ssc;
                printf("T733 ADSP lookup rc=%d sent=%u ack=%u start=%u first=%u packets=%u replies=%u fields=%x bound=%u\n",
                       c.rc, c.sent, c.delivered, c.sentMs, c.firstMs, c.packets, c.replies, c.flags,
                       unsigned(c.identified));
                printf("T733 ADSP result status=%u error=%u result=%u indications=%u events=%u faults=%u reason=%u\n",
                       c.status, c.error, c.result, c.indications, c.events, c.faults, c.reason);
                printf("T733 ADSP suid lists=%u count=%u discovery=%u answered=%u resume=%u ack=%u pending=%u\n",
                       c.lists, c.found, c.discoveries, unsigned(c.answered()), c.resumed, c.resumedAck, c.pending);
                printf("T733 ADSP release sent=%u ack=%u busy=%u reuse=%u reopen=%u\n",
                       c.drop, c.dropped, r.inflight, r.reused, r.reopened);
                if (mode >= 10) {
                    printf("T733 ADSP types complete=%x present=%x nul=%x last=%u pending=%u confirm=%u resume=%u\n",
                           c.complete, c.present, c.terminated, c.lastMs, c.flow, c.confirmSent, c.confirmAck);
                    printf("T733 ADSP matches accel=%u suid=%u timer=%u registry=%u async=%u gyro=%u mag=%u light=%u\n",
                           c.counts[0], c.counts[1], c.counts[2], c.counts[3], c.counts[4],
                           c.counts[5], c.counts[6], c.counts[7]);
                    if (mode >= 11) {
                        printf("T733 ADSP attrs single=%x sent=%x event=%x match=%x first=%u events=%u count=%u\n",
                               c.singles, c.requested(c.sent), c.received, c.typeMask,
                               c.attrMs, c.attrEvents, c.attrCount);
                        printf("T733 ADSP availability known=%x available=%x classified=%x physical=%x\n",
                               c.known, c.available, c.classified, c.physical);
                    }
                }
                c.forget();
                for (auto &word : router.frame) word = 0;
            }
            if (mode >= 12) {
                auto describe = [](unsigned kind, const AdspChannel &ch) {
                    printf("T733 ADSP endpoint kind=%u rc=%d accepted=%u opened=%u offered=%u remote=%u grants=%u denied=%u\n",
                           kind, ch.rc, unsigned(ch.local != 0), ch.opened, ch.offered,
                           ch.remoteOffers, ch.grants, ch.denied);
                    printf("T733 ADSP traffic kind=%u request=%u grant=%u sent=%u ack=%u reuse=%u received=%u\n",
                           kind, ch.request, ch.accepted, ch.sent, ch.delivered, ch.reused, ch.received);
                    printf("T733 ADSP disconnect kind=%u closing=%u ack=%u peer=%u reopen=%u\n",
                           kind, ch.closing, ch.ack, ch.peer, ch.newOpen);
                };
                describe(1, r.rpc);
                describe(2, r.apr);
                const auto &a = r.core;
                printf("T733 ADSP avcs rc=%d start=%u end=%u accepted=%u basic=%u status=%u done=%u\n",
                       a.rc, a.start, a.end, a.progress, a.basic, a.status, a.complete);
                printf("T733 ADSP avs services=%u mask=%x afe=%u asm=%u adm=%u\n",
                       a.services, a.mask, a.afe, a.asmApi, a.adm);
            }
            if (mode >= 13) {
                const auto &h = r.core;
                printf("T733 ADSP aprheader len=%u header=%u version=%u type=%u flags=%u size=%u match=%x reply=%u\n",
                       h.length, h.header, h.version, h.type, h.flags, h.sizeMatch, h.route, h.reply);
                const auto &p = d.domains;
                printf("T733 ADSP domains rc=%d found=%u sent=%u ack=%u start=%u first=%u last=%u packets=%u replies=%u\n",
                       p.rc, unsigned(d.domainPort() != 0), p.sent, p.delivered, p.start,
                       p.first, p.last, p.packets, p.replies);
                printf("T733 ADSP states valid=%x root=%u/%u/%u sensor=%u/%u/%u audio=%u/%u/%u\n",
                       p.valid, p.results[0].status, p.results[0].error, p.results[0].state,
                       p.results[1].status, p.results[1].error, p.results[1].state,
                       p.results[2].status, p.results[2].error, p.results[2].state);
                printf("T733 ADSP unbind pending=%u resume=%u ack=%u sent=%u done=%u\n",
                       p.pending, p.resumed, p.resumedAck, p.drop, p.dropped);
            }
            if (mode >= 14) {
                const auto &a = r.core.port;
                auto describePort = [](unsigned k, const audio::AprPort::Transaction &q) {
                    printf("T733 ADSP audiorx kind=%u rc=%d start=%u end=%u ack=%u reuse=%u got=%u status=%u done=%u\n",
                           k, q.rc, q.start, q.end, q.ack, q.reuse, q.received, q.status, q.complete);
                    printf("T733 ADSP audiohdr kind=%u len=%u header=%u version=%u type=%u flags=%u size=%u match=%x reply=%u accepted=%u basic=%u\n",
                           k, q.length, q.header, q.version, q.type, q.flags, q.sizeMatch, q.route, q.reply,
                           q.progress, q.basic);
                };
                describePort(1, a.ready);
                if (mode >= 16) describePort(3, a.setup);
                describePort(2, a.tdm);
                if (mode >= 16)
                    printf("T733 ADSP afeset bytes=%u readback=%x\n", a.setupBytes, a.readback);
                if (mode >= 15)
                    printf("T733 ADSP aferead v3=%u bytes=%u envelope=%x\n",
                           unsigned(a.v3), a.queryBytes(), a.paramHeader);
                printf("T733 ADSP tdm ready=%u fits=%u channels=%u rate=%u bits=%u slots=%u width=%u active=%x internal=%u sync=%u delay=%u\n",
                       a.running, unsigned(r.apr.space >= a.maxBytes()), a.channels, a.rate, a.width, a.slots,
                       a.slotWidth, a.activeSlots, a.internal, a.sync, a.delay);
            }
        }
        printf("T733 ADSP halt ready=%u ms=%u request=%u ack=%u clear=%u wait=%u kicks=%u\n",
               unsigned(ready), readinessMs, requested, endpoint.response, cleared, stopMs, endpoint.kicks);
        printf("T733 ADSP session rc=%d sent=%x completed=%x pending=%u released=%u\n",
               failure, calls, completed, unsigned(pending), unsigned(released));
        return released;
    }
};
} // namespace t733::sensors::runtime

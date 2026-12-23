// SPDX-License-Identifier: BSD-2-Clause-Patent
// LPASS GLINK. IPCRTR owns QRTR, APR owns bounded control requests, and
// FastRPC negotiates the endpoint without invoking any remote method.
#pragma once
#include "AdspLink.h"
#include "AdspDirectory.h"
#include "AdspChannel.h"

namespace t733::sensors {
struct AdspRouter : AdspQueue {
    static constexpr unsigned local = 1, helloBytes = 52, capacity = 2048, intents = 5;
    static constexpr unsigned maxWords = 4 + capacity/4;
    static constexpr unsigned op(unsigned cmd, unsigned id) { return cmd | (id << 16); }
    AdspDirectory directory {};
    AdspChannel rpc {}, apr {};
    audio::AprCore core {};
    bool services = false;
    unsigned closingServices = 0, servicesMs = 0;
    uint32_t frame[maxWords] {};
    unsigned remote = 0, count = 0, polls = 0, changed = 0, skipped = 0;
    unsigned bound = 0, accepting = 0, opened = 0, offered = 0, remoteOffers = 0;
    unsigned requested = 0, granted = 0, grants = 0, rejected = 0, notifications = 0;
    unsigned helloSent = 0, delivered = 0, received = 0;
    unsigned closing = 0, closed = 0, remoteClose = 0, quiet = 0, settled = 0;
    unsigned pendingAck = 0, last = 0, step = 0, peak = 0, idle = 0;
    unsigned closingMs = 0, nowMs = 0, reopened = 0;
    bool finished = false, query = false;

    // A remote intent is a grant of a single buffer, not a persistent
    // permission to submit. Only RX_DONE_W_REUSE restores its capacity.
    struct Offer { unsigned bytes, id; };
    Offer free[128] {};
    unsigned available = 0, inflight = 0, inflightId = 0, reused = 0;
    enum Action : unsigned { Hello = 1, Lookup, Resume, Release, State, StateResume, StateRelease };

    bool reserveOffer(unsigned bytes, Action action)
    {
        if (inflight || !bytes) return false;
        unsigned best = available;
        for (unsigned i = 0; i < available; ++i) {
            if (free[i].bytes >= bytes &&
                (best == available || free[i].bytes < free[best].bytes)) best = i;
        }
        if (best == available) return false;
        inflight = action;
        inflightId = free[best].id;
        return true;
    }

    bool complete(unsigned id, bool reuse)
    {
        if (!inflight || inflightId != id) return fail(-67);
        unsigned i = 0;
        while (i < available && free[i].id != id) ++i;
        if (i == available) return fail(-68);
        if (reuse) ++reused;
        else free[i] = free[--available];
        switch (inflight) {
            case Hello: delivered = 1; break;
            case Lookup: ++directory.ssc.delivered; break;
            case Resume: ++directory.ssc.resumedAck; break;
            case Release: directory.ssc.dropped = 1; break;
            case State: ++directory.domains.delivered; break;
            case StateResume: ++directory.domains.resumedAck; break;
            case StateRelease: directory.domains.dropped = 1; break;
            default: return fail(-69);
        }
        inflight = 0;
        inflightId = 0;
        return true;
    }

    bool attach(const AdspLink &link, unsigned mode)
    {
        step = 1;
        if (bound || !link.negotiated() || !link.selected || !(link.flags & 1) ||
            link.head != 16 || (link.tail != 8 && link.tail != 16) ||
            link.consumed != link.head || link.rxBytes != txBytes) return fail(-35);
        static_cast<AdspQueue &>(*this) = link;
        kicks = 0;
        remote = link.router;
        pendingAck = tail == 8;
        bound = 1;
        query = mode >= 9;
        if (mode >= 10) directory.ssc.target = SscLookup::types;
        directory.ssc.metadata = mode >= 11;
        services = mode >= 12;
        directory.domains.enabled = mode >= 13;
        core.port.enabled = mode >= 14;
        core.port.v3 = mode >= 15;
        core.port.configure = mode >= 16;
        return true;
    }

    struct Reply {
        uint32_t words[40] {};
        unsigned n = 0;
        bool notify = false;
        void put(unsigned first, unsigned second)
        {
            if (n < 40) { words[n] = first; words[n+1] = second; }
            n += 2;
        }
    };

    bool onOpen(Reply &out, unsigned id, unsigned length)
    {
        const auto *p = frame+2;
        for (unsigned i = 0; i < length; ++i) {
            const uint8_t c = p[i/4] >> (i%4*8);
            if ((i+1 == length) != (c == 0)) return fail(-36);
        }
        if (services && id != remote) {
            if (AdspLink::named(p, length, "fastrpcglink-apps-dsp")) {
                if ((!rpc.local && (closingServices || closing)) || (apr.owns(id) && !apr.done()))
                    return fail(-141);
                return rpc.open(out, 2, id, "fastrpcglink-apps-dsp") || fail(-142);
            }
            if (AdspLink::named(p, length, "apr_audio_svc")) {
                if ((!apr.local && (closingServices || closing)) || (rpc.owns(id) && !rpc.done()))
                    return fail(-143);
                return apr.open(out, 3, id, "apr_audio_svc") || fail(-144);
            }
            if ((rpc.owns(id) && !rpc.done()) || (apr.owns(id) && !apr.done())) return fail(-145);
        }
        // Both directions of our channel have finished and the peer has
        // consumed our CLOSE_ACK. Leave its next OPEN in the RX FIFO.
        if (closing && closed && remoteClose && !inflight &&
            AdspLink::named(p, length, "IPCRTR")) {
            reopened = 1;
            return true;
        }
        if (id != remote) {
            if (AdspLink::named(p, length, "IPCRTR") || ++skipped > 32) return fail(-37);
            return true;
        }
        if (accepting || !AdspLink::named(p, length, "IPCRTR")) return fail(-38);
        out.put(op(4, remote), 0);
        out.put(op(2, local), 7);
        out.put(0x52435049, 0x5254);
        accepting = 1;
        step = 3;
        return true;
    }

    bool process(Reply &out, unsigned id, unsigned arg)
    {
        if (last == 2) return onOpen(out, id, arg);
        if (last == 1 && pendingAck && id == 1 && arg == 1) {
            pendingAck = 0;
            return true;
        }
        if (last == 13 && !id && !arg) {
            out.notify = true;
            ++notifications;
            return true;
        }
        if (services) {
            if (rpc.handles(last, id))
                return rpc.dispatch(out, last, arg, frame, nowMs, nullptr) || fail(-146);
            if (apr.handles(last, id))
                return apr.dispatch(out, last, arg, frame, nowMs, &core) || fail(-147);
        }
        if (last == 4 && accepting && !opened && id == local && !arg) {
            opened = 1;
            step = 4;
            out.put(op(5, local), intents);
            for (unsigned i = 1; i <= intents; ++i) out.put(capacity, i);
            offered = intents;
            return true;
        }
        if (last == 11 && closing && !closed && id == local && !arg) {
            closed = 1;
            return true;
        }
        if (id != remote || !accepting || remoteClose) return fail(-39);
        if (last == 3 && !arg) {
            out.put(op(11, remote), 0);
            remoteClose = 1;
            return true;
        }
        if (last == 15) return true; // modem control signals, no reply
        if (last == 5) {
            for (unsigned i = 0; i < arg; ++i) {
                const unsigned bytes = frame[2+i*2], iid = frame[3+i*2];
                if (!bytes || ++remoteOffers > 128) return fail(-40);
                for (unsigned j = 0; j < available; ++j)
                    if (free[j].id == iid) return fail(-41);
                free[available++] = {bytes, iid};
            }
            return true;
        }
        if (!opened) return fail(-42);
        if (last == 7 && arg) {
            const bool grant = offered && arg <= capacity && !closing;
            out.put(op(8, local), unsigned(grant));
            if (grant) ++grants;
            else ++rejected;
            return true;
        }
        if (last == 8 && requested && !granted && arg == 1) {
            granted = 1;
            return true;
        }
        if (last == 6 || last == 14) return complete(arg, last == 14);
        if (last == 9 && arg && arg <= offered) {
            const int err = directory.receive(frame + 4, frame[2], nowMs);
            if (err) return fail(err);
            if (directory.bound && !closing) step = 6;
            out.put(op(14, local), arg);
            ++received;
            return true;
        }
        return fail(-43);
    }

    // A complete GLINK control or single, unfragmented QRTR datagram.
    // Validate the declared extent before every read of a variable part.
    bool take(const Port &p, unsigned &words, Reply &out)
    {
        const unsigned ready = p.incoming();
        if (!ready) return true;
        frame[0] = p.word(0);
        frame[1] = p.word(4);
        if (!p.matches(frame, 2)) { ++changed; return false; }
        const unsigned id = frame[0] >> 16, arg = frame[1];
        last = frame[0] & 65535;
        words = 2;
        if (last == 2) {
            if (!arg || arg > 32) return fail(-44);
            words += ((arg+7)&~7u)/4;
        } else if (last == 5) {
            if (!arg || arg > 64) return fail(-45);
            words += 2*arg;
        } else if (last == 9) {
            if (ready < 16) { ++changed; return false; }
            frame[2] = p.word(8);
            frame[3] = p.word(12);
            if (!p.matches(frame, 4)) { ++changed; return false; }
            if (!arg || !frame[2] || frame[3]) return fail(-46);
            if (services && (rpc.owns(id) || apr.owns(id))) {
                auto &ch = rpc.owns(id) ? rpc : apr;
                if (!ch.opened || ch.peer || arg > ch.offered || frame[2] > ch.capacity)
                    return fail(-148);
            } else if (!opened || id != remote || arg > offered || frame[2] < 20 ||
                       frame[2] > capacity || frame[2] % 4) return fail(-46);
            words = 4 + ((frame[2]+7)&~7u)/4;
        }
        if (words > maxWords) return fail(-47);
        if (ready < 4*words) { ++changed; return false; }
        for (unsigned i = last == 9 ? 4 : 2; i < words; ++i) frame[i] = p.word(4*i);
        if (!p.matches(frame, words)) { ++changed; return false; }
        if (++count > 512) return fail(-48);
        return process(out, id, arg);
    }

    void sendHello(Reply &out)
    {
        // QRTR v1, control ports, 20-byte HELLO. The 52-byte packet
        // occupies 56 bytes on GLINK. All reserved fields remain zero.
        out.put(op(9, local), inflightId);
        out.put(helloBytes, 0);
        out.put(1, AdspDirectory::routerHello);
        out.put(AdspDirectory::local, AdspDirectory::control);
        out.put(0, 20);
        out.put(~0u, AdspDirectory::control);
        out.put(AdspDirectory::routerHello, 0);
        out.put(0, 0);
        out.put(0, 0);
        helloSent = 1;
        step = 5;
    }

    void clientPacket(Reply &out, Action action, unsigned port)
    {
        auto &c = directory.ssc;
        auto &d = directory.domains;
        const unsigned client = action >= State ? AdspDomain::client : SscLookup::client;
        const bool message = action == Lookup || action == State;
        const bool release = action == Release || action == StateRelease;
        uint32_t data[24] {};
        unsigned length = 20;
        if (action == State) {
            length = d.encode(reinterpret_cast<uint8_t *>(data), sizeof(data));
            if (!length) { d.fault(-7); return; }
        } else if (action == Lookup) {
            length = c.encode(reinterpret_cast<uint8_t *>(data), sizeof(data));
            if (!length) { c.fault(-122); return; }
        } else {
            data[0] = release ? 6 : 7; // DEL_CLIENT or RESUME_TX
            data[1] = AdspDirectory::local;
            data[2] = client;
        }
        const unsigned packet = 32+((length+3)&~3u);
        const unsigned words = ((length+7)&~7u)/4;
        if (words > 24 || out.n + 12 + words > 40 || !reserveOffer(packet, action)) return;
        out.put(op(9, local), inflightId);
        out.put(packet, 0);
        out.put(1, message ? 1 : data[0]);
        out.put(AdspDirectory::local, client);
        const bool confirm = action == Lookup && c.flow == 4;
        out.put(unsigned(confirm), length);
        out.put(directory.node, release ? AdspDirectory::control : port);
        for (unsigned i = 0; i < words; i += 2) out.put(data[i], data[i+1]);
        if (action == Lookup) {
            c.port = port;
            if (!c.sent) c.sentMs = nowMs;
            if (c.sent == c.target) c.attrMs = nowMs;
            ++c.sent;
            c.lastMs = nowMs;
            ++c.flow;
            if (confirm) ++c.confirmSent;
        } else if (action == State) {
            d.port = port;
            if (!d.sent) d.start = nowMs;
            ++d.sent;
            d.last = nowMs;
        } else if (action == StateResume) {
            --d.pending;
            ++d.resumed;
        } else if (action == StateRelease) {
            d.drop = 1;
        } else if (action == Resume) {
            --c.pending;
            ++c.resumed;
        } else c.drop = 1;
        idle = 0;
    }

    // Separate client and endpoint from SSC. Complete the fixed list
    // before SSC discovery begins, with no subscription or retries.
    void advanceDomains(Reply &out)
    {
        auto &d = directory.domains;
        if (!d.enabled || d.finished() || d.drop || nowMs < 5500) return;
        const unsigned port = directory.domainPort();
        if (d.sent && port != d.port) d.fault(-8);
        if (d.sent > d.replies && nowMs - d.last >= 1300) d.fault(-9);
        if (nowMs >= 9500 && d.replies != d.count) d.fault(port ? -10 : -11);
        if (inflight || d.sent != d.delivered || out.n) return;
        if (d.pending && d.port == port && port) clientPacket(out, StateResume, port);
        else if (idle >= 5 && d.sent && (d.rc || d.replies == d.count))
            clientPacket(out, StateRelease, d.port);
        else if (idle >= 5 && port && d.ready() && d.sent < d.count &&
                 (!d.sent || nowMs - d.last >= 200))
            clientPacket(out, State, port);
    }

    void advanceClient(Reply &out)
    {
        auto &c = directory.ssc;
        const unsigned port = directory.clientPort();
        if (!c.sent) {
            if ((!port && nowMs >= 2000) || nowMs >= (c.metadata ? 13000u : 2000u))
                c.fault(port ? -124 : -123);
            else if (port && idle >= 5 && c.due(nowMs))
                clientPacket(out, Lookup, port);
            return;
        }
        if (!port || c.port != port) c.fault(-125);
        if (nowMs - c.lastMs >= 1300 && !c.answered()) c.fault(-126);
        if (nowMs >= (c.metadata ? 16500u : 4960u) && !c.answered()) c.fault(-127);
        if (inflight || c.sent != c.delivered || c.drop) return;
        if (c.pending && c.port == port) clientPacket(out, Resume, port);
        else if (c.due(nowMs) && idle >= (c.sent >= c.target ? 10u : 3u)) clientPacket(out, Lookup, port);
        else if (idle >= 6 && (c.rc || c.answered())) clientPacket(out, Release, c.port);
    }

    bool exchange(const Endpoint &owner, const PipeView &v, unsigned elapsed)
    {
        if (rc || finished || !bound) return false;
        ++polls;
        nowMs = elapsed;
        auto &c = directory.ssc;
        const bool delayed = c.metadata && directory.bound && delivered && !pendingAck;
        if (elapsed >= (delayed ? 18750u : query ? 6900u : 3500u) ||
            polls > (delayed ? 2160u : 760u) ||
            (closing && elapsed - closingMs >= 900))
            return fail(-61);
        if (!v.descriptor) return true;
        if (!valid(owner, v)) return fail(-62);
        Port port{v};
        if (!port.stable()) { ++changed; return true; }
        consumed = v.txRead;
        const unsigned bytes = port.incoming();
        if (bytes > rxBytes-reserve || port.outgoing() > txBytes-reserve) return fail(-63);
        if (bytes > peak) peak = bytes;
        if (port.outgoing()) return true;
        if (step == 1) step = 2;
        Reply out {};
        unsigned words = 0;
        if (!take(port, words, out)) return !rc;
        if (words) idle = 0;
        else ++idle;
        if (opened && !closing && !remoteClose && !helloSent) {
            if ((!requested || granted) && reserveOffer(helloBytes, Hello)) sendHello(out);
            else if (!requested && idle >= 3) {
                out.put(op(7, local), helloBytes);
                requested = 1;
            }
        }
        const bool routed = opened && helloSent && delivered && directory.bound && !pendingAck;
        if (query && routed && !closing && !remoteClose) {
            advanceDomains(out);
            advanceClient(out);
        }
        if (services && routed && !closing && !remoteClose && !closingServices &&
            !out.n && idle >= 5 && elapsed >= 750 && elapsed < (directory.domains.enabled ? 3500u : 2000u) &&
            !apr.version(out, core, elapsed)) return fail(-149);
        if (services && apr.local && !core.complete && !core.rc &&
            ((core.start && elapsed - core.start >= 1300) ||
             elapsed >= (directory.domains.enabled ? 5000u : 3500u))) core.rc = -10;
        if (core.port.enabled) {
            core.port.ready.timeout(elapsed);
            core.port.setup.timeout(elapsed);
            core.port.tdm.timeout(elapsed);
            const auto &d = directory.domains;
            if (routed && !closing && !remoteClose && !closingServices && !out.n && idle >= 5 &&
                !d.rc && d.finished() && d.replies == d.count && d.results[0].state == AdspDomain::Up &&
                d.results[2].state == AdspDomain::Up && !apr.queryPort(out, core, elapsed)) return fail(-151);
        }
        const bool drained = !inflight && directory.domains.finished() && (!query || (!c.sent ? c.rc != 0 :
                             c.delivered == c.sent && c.dropped && !c.pending && c.resumed == c.resumedAck));
        if (reopened) words = 0;
        const bool end = remoteClose || elapsed >= (delayed ? 17600u : query ? 5750u : 2300u) ||
                         (routed && drained && elapsed >= 1000 && idle >= 12);
        if (services && !closingServices && (end || elapsed >= 16650)) {
            rpc.close(out);
            apr.close(out);
            closingServices = 1;
            servicesMs = elapsed;
        }
        const bool released = rpc.done() && apr.done();
        if (closingServices && !released && elapsed - servicesMs >= 900) return fail(-150);
        if (accepting && !closing && end && released) {
            out.put(op(3, local), 0);
            closing = 1;
            closingMs = elapsed;
            step = 7;
        }
        if (out.n > 40) return fail(-64);
        if (words || out.n) {
            const bool ok = publish(owner, port, frame, words, out.words, out.n, out.notify);
            if (last == 9 && words) for (unsigned i = 0; i < words; ++i) frame[i] = 0;
            if (!ok) return false;
            return true;
        }
        if (closed && (reopened || idle >= (remoteClose ? 2u : 10u))) {
            quiet = !reopened;
            settled = elapsed;
            step = 8;
            finished = true;
            if (!routed || !drained || !released) return fail(-65);
            return false;
        }
        return true;
    }
};
} // namespace t733::sensors

// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "T733Adc7Info.h"
#include "Adc7Curve.h"
#include "NativeQcomSpmi.h"
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <mach/mach_time.h>
#include <sys/reboot.h>

namespace {
using namespace t733::adc7;
constexpr uint8_t peripheral = 0x31;
constexpr uint8_t eoc = 1;
constexpr uint8_t request = 0x80;
constexpr unsigned timeoutMs = 501;
constexpr uint16_t inputs[] = {battery, charger};
enum Step : unsigned { Inspect, Register, Configure, Arm, Trigger, Wait, Check, Data, Clear, Done };

// No PMIC traffic or pointer to a stack frame from interrupt context.
static unsigned deliveries, invoked;
void completion(void *)
{
    __atomic_add_fetch(&deliveries, 1u, __ATOMIC_RELEASE);
}
unsigned count()
{
    return __atomic_load_n(&deliveries, __ATOMIC_ACQUIRE);
}

struct Irq {
    uint8_t rt, sense[3], enabled, latched;
    NativeQcomSpmiIrqState arb;

    int read()
    {
        int rc = native_qcom_spmi_read(0, 0x3110, &rt, 1);
        if (!rc) rc = native_qcom_spmi_read(0, 0x3111, sense, sizeof(sense));
        if (!rc) rc = native_qcom_spmi_read(0, 0x3115, &enabled, 1);
        if (!rc) rc = native_qcom_spmi_read(0, 0x3118, &latched, 1);
        if (!rc) rc = native_qcom_spmi_irq_state(0, peripheral, &arb);
        return rc;
    }
    bool matches(const Irq &other) const
    {
        return enabled == other.enabled && latched == other.latched &&
            arb.access == other.arb.access && arb.pending == other.arb.pending &&
            sense[0] == other.sense[0] && sense[1] == other.sense[1] && sense[2] == other.sense[2];
    }
    bool raisedOnly() const
    {
        return (sense[0] & eoc) && (sense[1] & eoc) && !(sense[2] & eoc) && enabled == eoc;
    }
};

struct Selection {
    uint8_t sid, bytes[4];

    bool equals(const Selection &other) const
    {
        return sid == other.sid && bytes[0] == other.bytes[0] && bytes[1] == other.bytes[1] &&
            bytes[2] == other.bytes[2] && bytes[3] == other.bytes[3];
    }
    int read()
    {
        uint8_t before = 0, after = 0;
        int rc = native_qcom_spmi_read(0, 0x3108, &before, 1);
        if (!rc && (before & 0x83) != eoc) return -16;
        if (!rc) rc = native_qcom_spmi_read(0, 0x3140, &sid, 1);
        if (!rc) rc = native_qcom_spmi_read(0, 0x3142, bytes, sizeof(bytes));
        if (!rc) rc = native_qcom_spmi_read(0, 0x3108, &after, 1);
        if (!rc && before != after) return -11;
        return rc;
    }
    int confirm() const
    {
        Selection actual {};
        int rc = actual.read();
        return rc ? rc : (equals(actual) ? 0 : -11);
    }
    int write() const
    {
        // The selected slave is already PM7325. Leave SID and calibration
        // registers alone. A four-byte burst never reaches the request port.
        int rc = native_qcom_spmi_write(0, 0x3142, bytes, sizeof(bytes));
        return rc ? rc : confirm();
    }
};

// The boot thread publishes ownership once after its last confirmed EOC.
// The existing battery worker is the only subsequent client. The IRQ callback
// stays registered but the source is disabled between batches.
struct Monitor {
    unsigned available, sequence, delivered;
    uint64_t next;
    Selection original;
    Irq idle;

    void schedule(unsigned total)
    {
        delivered = total;
        clock_interval_to_deadline(30, NSEC_PER_SEC, &next);
        __atomic_store_n(&available, 1u, __ATOMIC_RELEASE);
    }
};
static Monitor cell;

struct Batch {
    Selection original, selected;
    Irq saved;
    Step step;
    unsigned previous, shots, samples[2];
    uint16_t codes[2][sampleCount];
    bool registered, touched, inFlight;
    ChargerPin pin;
    bool checked;
    int pinResult;

    unsigned edges() const { return count() - previous; }

    int resume()
    {
        NativeQcomSpmiRoute route {};
        int rc = native_qcom_spmi_route(0, peripheral, &route);
        if (rc) return rc;
        if (route.command != 101 || route.interrupt != 101 || route.ee ||
            route.writeOwner || route.irqOwner || !route.registered ||
            !saved.matches(cell.idle) || !cellInputReady() || edges()) return -16;
        if (get_system_inshutdown()) return -4;
        // Registration belongs to completion() for this boot. Reapply
        // just the EOC rising edge, without changing any other source.
        registered = touched = true;
        constexpr uint8_t sense[] = {eoc, eoc, 0};
        for (unsigned i = 0; i < 3; ++i) {
            rc = native_qcom_spmi_update8(0, 0x3111 + i, eoc, sense[i]);
            if (rc) return rc;
        }
        Irq now {};
        rc = now.read();
        if (rc) return rc;
        if (now.enabled || now.latched || now.arb.pending || now.arb.access || edges()) return -11;
        constexpr uint8_t clearAndEnable[] = {eoc, eoc};
        return native_qcom_spmi_write(0, 0x3114, clearAndEnable, sizeof(clearAndEnable));
    }

    int begin(bool refresh)
    {
        Irq again {};
        int rc = saved.read();
        if (!rc) rc = again.read();
        bool stable = !rc && again.matches(saved) && again.rt == saved.rt;
        if (!refresh) {
            printf("T733 adc7: irq rc=%d stable=%u rt=%x edge=%x high=%x low=%x enable=%x latch=%x access=%x pending=%x\n",
                rc, unsigned(stable), saved.rt, saved.sense[0], saved.sense[1], saved.sense[2],
                saved.enabled, saved.latched, saved.arb.access, saved.arb.pending);
        }
        if (rc) return rc;
        if (!stable || saved.enabled || saved.latched || saved.arb.access || saved.arb.pending) return -16;
        rc = original.confirm();
        if (rc || get_system_inshutdown()) return rc ? rc : -4;
        step = Register;
        if (refresh) return resume();
        rc = native_qcom_spmi_irq_register_edges(0, peripheral, eoc, 0, completion, nullptr);
        // The immutable route was already validated. A busy result means
        // another client owns configuration and we must not touch its bits.
        touched = rc != -16;
        registered = !rc;
        return rc;
    }

    int one(uint16_t &code)
    {
        step = Arm;
        Irq state {};
        int rc = selected.confirm();
        if (!rc) rc = state.read();
        if (rc) return rc;
        if (!state.raisedOnly() || state.latched || state.arb.pending || state.arb.access ||
            edges() != shots || !native_qcom_spmi_irq_rearm(0, peripheral)) return -16;
        rc = state.read();
        if (rc) return rc;
        if (!state.raisedOnly() || state.latched || state.arb.pending || state.arb.access != 1 ||
            edges() != shots || get_system_inshutdown()) return -11;

        step = Trigger;
        uint64_t deadline = 0;
        clock_interval_to_deadline(timeoutMs, NSEC_PER_MSEC, &deadline);
        inFlight = true;
        rc = native_qcom_spmi_write(0, 0x3147, &request, 1);
        if (rc) return rc;
        ++shots;
        step = Wait;
        while (edges() < shots && mach_absolute_time() < deadline) IOSleep(1);
        native_qcom_spmi_irq_mask(0, peripheral);
        if (edges() != shots || mach_absolute_time() >= deadline) return -60;
        step = Check;
        rc = state.read();
        if (rc) return rc;
        if (!state.raisedOnly() || state.latched != eoc || state.arb.pending != eoc ||
            state.arb.access || edges() != shots) return -11;
        rc = selected.confirm();
        if (rc) return rc;
        inFlight = false;
        step = Data;
        uint8_t bytes[2] {};
        rc = native_qcom_spmi_read(0, 0x3150, bytes, sizeof(bytes));
        if (!rc) rc = selected.confirm();
        if (rc || edges() != shots) return rc ? rc : -11;
        code = uint16_t(bytes[0]) | (uint16_t(bytes[1]) << 8);
        if (!code || code > 0x7fff) return -5;
        step = Clear;
        return native_qcom_spmi_irq_ack(0, peripheral);
    }

    int run(bool highZ, bool refresh = false)
    {
        selected = original;
        int rc = begin(refresh);
        if (rc) return rc;
        for (unsigned i = 0; i < (refresh ? 1u : 2u); ++i) {
            step = Configure;
            rc = selected.confirm();
            if (rc || get_system_inshutdown()) return rc ? rc : -4;
            selected.bytes[0] = (original.bytes[0] & ~0x7cu) | 0x18;
            selected.bytes[1] = original.bytes[1] & ~7u;
            selected.bytes[2] = uint8_t(inputs[i] & 0xff);
            selected.bytes[3] = (original.bytes[3] & ~15u) | 2;
            rc = selected.write();
            if (rc) return rc;
            if (highZ && inputs[i] == charger) {
                if (get_system_inshutdown()) return -4;
                checked = true;
                pinResult = pin.enter();
                if (pinResult) return pinResult;
            }
            for (auto &code : codes[i]) {
                rc = one(code);
                if (rc) return rc;
                ++samples[i];
            }
        }
        step = Done;
        return 0;
    }

    int finish()
    {
        if (!touched) return 0;
        if (registered) native_qcom_spmi_irq_mask(0, peripheral);
        int result = native_qcom_spmi_write(0, 0x3116, &eoc, 1);
        // Never retrigger a timed-out conversion. Only an idle controller
        // still holding this batch's selector may have its parameters reset.
        Selection now {};
        int rc = now.read();
        if (!rc && now.equals(selected)) {
            if (inFlight) {
                IOSleep(1);
                rc = selected.confirm();
            }
            if (!rc && !now.equals(original)) rc = original.write();
        } else if (!rc && !now.equals(original)) {
            rc = -11;
        }
        if (!result) result = rc;
        if (registered) {
            rc = native_qcom_spmi_irq_ack(0, peripheral);
            if (!result) result = rc;
        }
        // Only bit 0 was claimed. Never rewrite any unrelated source.
        for (unsigned i = 0; i < 3; ++i) {
            rc = native_qcom_spmi_update8(0, 0x3111 + i, eoc, saved.sense[i]);
            if (!result) result = rc;
        }
        Irq check {};
        rc = check.read();
        if (!rc && !check.matches(saved)) rc = -11;
        if (!rc) rc = original.confirm();
        return result ? result : rc;
    }
};
} // namespace

extern "C" void t733_adc7_sample(uint8_t sid, const uint8_t (&initial)[4], unsigned mode)
{
    if (__atomic_exchange_n(&invoked, 1u, __ATOMIC_ACQ_REL)) return;
    const bool highZ = mode >= 3;
    Batch batch {};
    batch.original.sid = sid;
    for (unsigned i = 0; i < 4; ++i) batch.original.bytes[i] = initial[i];
    const int rc = batch.run(highZ);
    // All paths unwind the pin and ADC independently. Never convert a
    // partial batch or treat an unconfirmed restore as usable data.
    const int pinRestore = batch.pin.leave();
    const int restore = batch.finish();
    const unsigned edges = count();
    if (highZ) {
        printf("T733 thermal: gpio2 checked=%u attempted=%u isolated=%u rc=%d restore=%d\n",
            unsigned(batch.checked), unsigned(batch.pin.attempted), unsigned(batch.pin.confirmed),
            batch.pinResult, pinRestore);
    }
    printf("T733 adc7: batch rc=%d step=%u shots=%u edges=%u irq=%u touched=%u restore=%d battery=%u charger=%u\n",
        rc, unsigned(batch.step), batch.shots, edges, unsigned(batch.registered), unsigned(batch.touched),
        restore, batch.samples[0], batch.samples[1]);
    if (rc || restore || pinRestore || (highZ && !batch.pin.confirmed) ||
        edges != 2 * sampleCount || edges != batch.shots) return;
    bool cellValid = false;
    for (unsigned i = 0; i < 2; ++i) {
        Reading reading {};
        const Result result = convert(inputs[i], batch.codes[i], reading);
        if (inputs[i] == battery) cellValid = result == Result::Valid;
        printf("T733 adc7: input=%x samples=%u quality=%u uv=%u decic=%d\n",
            inputs[i], batch.samples[i], unsigned(result), reading.microvolts, reading.deciC);
    }
    if (mode == 4 && cellValid && !get_system_inshutdown() && cellInputReady()) {
        cell.original = batch.original;
        cell.idle = batch.saved;
        cell.schedule(edges);
    }
}

extern "C" bool t733_adc7_cell(T733CellReading *out)
{
    if (!out || get_system_inshutdown() ||
        !__atomic_exchange_n(&cell.available, 0u, __ATOMIC_ACQ_REL)) return false;
    if (mach_absolute_time() < cell.next) {
        __atomic_store_n(&cell.available, 1u, __ATOMIC_RELEASE);
        return false;
    }
    Batch batch {};
    batch.original = cell.original;
    batch.previous = cell.delivered;
    int rc = batch.run(false, true);
    const int restore = batch.finish();
    const unsigned edges = batch.edges();
    if (!rc && (edges != sampleCount || batch.shots != sampleCount ||
                batch.samples[0] != sampleCount || !cellInputReady())) rc = -11;
    Reading reading {};
    Result result = Result::InvalidCode;
    if (!rc && !restore) result = convert(battery, batch.codes[0], reading);
    *out = {++cell.sequence, reading.deciC, result == Result::Valid};
    printf("T733 thermal: cell seq=%u rc=%d step=%u shots=%u edges=%u restore=%d quality=%u uv=%u decic=%d\n",
           out->sequence, rc, unsigned(batch.step), batch.shots, edges, restore,
           unsigned(result), reading.microvolts, reading.deciC);
    // No automatic retry after a timeout, unexpected edge or uncertain restoration.
    if (out->valid && !get_system_inshutdown()) cell.schedule(batch.previous + edges);
    return true;
}

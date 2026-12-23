// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "T733Pen.h"
#include "NativeGeniI2c.h"
#include "T733Tlmm.h"
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <mach/mach_time.h>
#include <pexpert/pexpert.h>

extern "C" {
int t733_pen_prepare(void *);
void t733_pen_drive(void *, unsigned, bool);
int t733_pen_read(void *, unsigned);
bool t733_pen_owned(void);
int t733_pen_arm(T733TlmmHandler);
bool t733_pen_restore(void);
}

namespace {
constexpr unsigned irq = 39;
constexpr uint8_t address = 0x56;
enum Phase : unsigned { Dormant, Starting, Ready, Suspended, Stopped, Failed, Waiting };
static unsigned state, pending, stopRequested, handoffFault;
static void *boardGcc;
static unsigned power = 1; // Generation with the desired display state in bit zero.
static int lastError;
struct Counters {
    unsigned frames, discarded, other, invalid, busErrors, hidErrors;
    unsigned hover, contact, pressure, tilt, barrel, inverted;
    unsigned reports, releases, timeouts, pauses;
};
static Counters stats;

// These fields have a single writer and must never be read by diagnostics.
static NativeGeniI2c *bus;
static W9021::Limits limits;
static T733Pen::Report previous;
static unsigned transform;
static uint64_t releaseBy;
enum class ReleaseCause : unsigned { None, Range, Display, Timeout, Error, Stop };
static ReleaseCause releaseCause;
static bool releaseFailed;
static unsigned retries;
static uint32_t lastHidError;

static unsigned load(const unsigned &value) { return __atomic_load_n(&value, __ATOMIC_ACQUIRE); }
static void store(unsigned &value, unsigned n) { __atomic_store_n(&value, n, __ATOMIC_RELEASE); }
static unsigned count(unsigned &value) { return __atomic_add_fetch(&value, 1u, __ATOMIC_RELAXED); }

static void signalWorker(unsigned, void *)
{
    store(pending, 1);
    thread_wakeup(reinterpret_cast<event_t>(&pending));
}

static void waitEvent(uint64_t deadline)
{
    if (!__atomic_exchange_n(&pending, 0u, __ATOMIC_ACQ_REL)) {
        event_t event = reinterpret_cast<event_t>(&pending);
        if (deadline) {
            assert_wait_deadline(event, THREAD_UNINT, deadline);
        } else {
            assert_wait(event, THREAD_UNINT);
        }
        if (__atomic_exchange_n(&pending, 0u, __ATOMIC_ACQ_REL)) {
            clear_wait(current_thread(), THREAD_AWAKENED);
        }
        thread_block(THREAD_CONTINUE_NULL);
    }
}

static int receive(uint8_t *data, size_t size)
{
    if (!t733_pen_owned()) {
        return -16;
    }
    return native_geni_i2c_write_read(bus, address, nullptr, 0, data, size);
}

// During identification only, confirm that the existing open-drain
// transitions at the address phase really reach the input pads. Never
// synthesize clocks or store report data.
struct PadCheck {
    unsigned low[2], misses[2];
    bool active;
};
static PadCheck pads;

static void driveChecked(void *context, unsigned line, bool low)
{
    t733_pen_drive(context, line, low);
    if (pads.active && line < 2 && low && pads.low[1] <= 9) {
        ++pads.low[line];
        IODelay(1);
        if (t733_pen_read(context, line) != 0) {
            ++pads.misses[line];
        }
    }
}

static int identify(void *gcc)
{
    // Begin the normal-address query only after the rail owner has
    // acknowledged the working voltage and enable request.
    IOSleep(200);
    if (load(stopRequested)) {
        return -16;
    }
    int result = -6;
    uint8_t data[W9021::queryBytes] = {};
    for (unsigned i = 0; i < 3 && !load(stopRequested); ++i) {
        if (i) {
            IOSleep(25);
        }
        if (load(stopRequested)) {
            return -16;
        }
        pads = {};
        pads.active = true;
        result = receive(data, sizeof(data));
        pads.active = false;
        const int sda = t733_pen_read(gcc, 0), scl = t733_pen_read(gcc, 1);
        printf("T733 pen: address try=%u low=%u/%u missed=%u/%u idle=%d/%d result=%d\n",
            i + 1, pads.low[0], pads.low[1], pads.misses[0], pads.misses[1], sda, scl, result);
        if (pads.misses[0] || pads.misses[1] || sda != 1 || scl != 1) {
            count(stats.busErrors);
            return -5;
        }
        if (result) {
            count(stats.busErrors);
            if (result == -6) {
                continue; // A device that is still starting may NACK the address.
            }
            return result;
        }
        if (!W9021::identify(data, sizeof(data), limits)) {
            result = -71;
            continue;
        }
        printf("T733 pen: limits project=%u firmware=%x x=%u y=%u pressure=%u tilt=%u/%u distance=%u\n",
            limits.project, limits.firmware, limits.x, limits.y, limits.pressure,
            limits.tiltX, limits.tiltY, limits.distance);
        return T733Pen::supported(limits) ? 0 : -22;
    }
    return result ? result : -6;
}

static bool sendReport(const T733Pen::Report &report)
{
    const uint32_t status = T733Pen::publish(report);
    if (status) {
        lastHidError = status;
        count(stats.hidErrors);
        return false;
    }
    count(stats.reports);
    return true;
}

static bool releaseTip(ReleaseCause cause)
{
    if (!releaseBy) {
        return true;
    }
    if (releaseFailed) {
        // The same failed release can reach both error and exit paths.
        return false;
    }
    releaseCause = cause;
    auto outside = T733Pen::release(previous);
    for (unsigned i = 0; i < 3; ++i) {
        if (i) {
            ++retries;
            IOSleep(2);
        }
        if (sendReport(outside)) {
            count(stats.releases);
            previous = {};
            releaseBy = 0;
            return true;
        }
    }
    releaseFailed = true;
    return false;
}

static int deliver(const uint8_t *data, unsigned generation)
{
    W9021::Sample sample = {};
    const auto packet = W9021::decode(limits, data, W9021::eventBytes, sample);
    if (packet == W9021::Packet::Other) {
        count(stats.other);
        return 0;
    }
    if (packet == W9021::Packet::Invalid) {
        count(stats.invalid);
        return -71;
    }
    if (packet == W9021::Packet::ProximityOut) {
        return releaseTip(ReleaseCause::Range) ? 0 : -5;
    }
    auto report = T733Pen::position(limits, sample, transform);
    if (load(power) != generation || load(stopRequested)) {
        count(stats.discarded);
        return 0;
    }
    if (!sendReport(report)) {
        return -5;
    }
    previous = report;
    // A lost range-exit interrupt must not leave the pen touching the panel.
    clock_interval_to_deadline(180, NSEC_PER_MSEC, &releaseBy);
    if (sample.pressure) {
        count(stats.pressure);
    }
    if (sample.tiltX || sample.tiltY) {
        count(stats.tilt);
    }
    if (sample.barrel) {
        count(stats.barrel);
    }
    if (sample.inverted) {
        count(stats.inverted);
    }
    if (count(sample.contact ? stats.contact : stats.hover) == 1) {
        printf("T733 pen: first report contact=%u\n", sample.contact);
    }
    return 0;
}

static int service()
{
    int result = t733_pen_arm(signalWorker);
    if (result) {
        return result;
    }
    unsigned generation = 0;
    unsigned burst = 0;
    unsigned errors = 0;
    bool discard = true;
    // Once the IRQ is armed, even a simultaneous stop must take the
    // masked, accounted exit path before restoring the pins.
    store(state, (load(power) & 1) ? Ready : Suspended);
    printf("T733 pen: IOHIDEventDriver ready irq=39 transform=%u\n", transform);
    for (;;) {
        t733_tlmm_irq_mask(irq);
        if (load(stopRequested)) {
            return 0;
        }
        const unsigned wanted = load(power);
        if (wanted != generation || !generation) {
            if (!releaseTip(ReleaseCause::Display)) {
                return -5;
            }
            generation = wanted;
            discard = true;
            burst = 0;
            errors = 0;
            store(state, (generation & 1) ? Ready : Suspended);
        }
        if (!(generation & 1)) {
            waitEvent(0);
            continue;
        }
        if (releaseBy && mach_absolute_time() >= releaseBy) {
            count(stats.timeouts);
            if (!releaseTip(ReleaseCause::Timeout)) {
                return -5;
            }
        }
        // Rearm checks the line under the TLMM lock. A low level keeps
        // IRQ39 masked until its report has been consumed on this thread.
        if (t733_tlmm_irq_rearm(irq)) {
            discard = false;
            burst = 0;
            waitEvent(releaseBy);
            continue;
        }
        if (++burst > 32 || t733_tlmm_level(irq) != 0) {
            if (burst > 32) {
                return -60;
            }
            continue;
        }
        if (burst % 4 == 0) {
            count(stats.pauses);
            IOSleep(2);
            if (load(power) != generation || load(stopRequested) || t733_tlmm_level(irq) != 0) {
                continue;
            }
        }
        uint8_t data[W9021::eventBytes] = {};
        result = receive(data, sizeof(data));
        if (result) {
            count(stats.busErrors);
        } else {
            count(stats.frames);
            if (discard || load(power) != generation || load(stopRequested)) {
                count(stats.discarded);
            } else {
                result = deliver(data, generation);
            }
        }
        if (result) {
            if (!releaseTip(ReleaseCause::Error) || (result != -6 && result != -71) || ++errors >= 3) {
                return result;
            }
            IOSleep(10);
        } else {
            errors = 0;
        }
    }
}

static void finish(int result)
{
    if (load(state) == Ready || load(state) == Suspended) {
        t733_tlmm_irq_mask(irq);
        if (!releaseTip(result ? ReleaseCause::Error : ReleaseCause::Stop) && !result) {
            result = -5;
        }
        previous = {};
        // Publish the single-writer totals before allowing the radio owner
        // to resume. A missing HID release must not strand the power rail.
        printf("T733 pen: HID final reports=%u hover=%u contact=%u releases=%u pending=%u hid=%u retry=%u last=%x cause=%u result=%d\n",
            load(stats.reports), load(stats.hover), load(stats.contact), load(stats.releases),
            unsigned(releaseBy != 0), load(stats.hidErrors), retries, lastHidError, unsigned(releaseCause), result);
    }
    if (!t733_pen_restore()) {
        // Publish a permanent fault before the radio worker can see quiet.
        // The worker has stopped I/O, but no longer has a proven handoff.
        store(handoffFault, 1);
        if (!result) {
            result = -5;
        }
    }
    __atomic_store_n(&lastError, result, __ATOMIC_RELEASE);
    store(state, (releaseFailed || (result && !load(stopRequested))) ? Failed : Stopped);
    t733_pen_dump();
}

static void worker(void *, wait_result_t)
{
    using T733Pen::HidStage;
    int result = 0;
    if (!load(stopRequested)) {
        unsigned match = 0, polls = 0;
        HidStage stage = T733Pen::startHid();
        if (stage == HidStage::Ready) {
            stage = HidStage::Binding;
            while (!load(stopRequested) && polls < 200) {
                ++polls;
                match = T733Pen::binding();
                if (match == T733Pen::Compatible) {
                    stage = HidStage::Ready;
                    break;
                }
                IOSleep(25);
            }
            if (load(stopRequested)) {
                stage = HidStage::Stopping;
            }
        }
        printf("T733 pen: HID stage=%u match=%x polls=%u\n", unsigned(stage), match, polls);
        if (stage == HidStage::Ready) {
            if (!load(stopRequested)) {
                result = service();
            }
        } else if (stage != HidStage::Stopping) {
            result = stage == HidStage::Binding ? -60 : -19;
        }
    }
    finish(result);
    thread_terminate(current_thread());
}
} // namespace

extern "C" bool t733_pen_waiting(void)
{
    return load(state) == Waiting && !load(stopRequested);
}

extern "C" bool t733_pen_quiet(void)
{
    const unsigned s = load(state);
    return s == Dormant || s == Failed || s == Stopped || s == Waiting;
}

extern "C" bool t733_pen_handoff_ok(void)
{
    return !load(handoffFault);
}

// The radio worker is the sole caller of these handoff functions. It
// never touches the bus once the input thread is running.
extern "C" bool t733_pen_safe_to_enable(void)
{
    return load(state) == Starting && !load(stopRequested) && bus &&
        t733_pen_owned() && t733_tlmm_level(irq) == 1 &&
        t733_pen_read(boardGcc, 0) == 1 && t733_pen_read(boardGcc, 1) == 1;
}

extern "C" bool t733_pen_claim_bus(void)
{
    unsigned expected = Waiting;
    if (load(stopRequested) || !__atomic_compare_exchange_n(&state, &expected, Starting,
            false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        return false;
    }
    const NativeGeniI2cConfig board = {
        0, 0, 0, 0, 0, 100000, 1000, boardGcc, t733_pen_prepare, driveChecked, t733_pen_read
    };
    int result = native_geni_i2c_start_gpio(&board, &bus);
    if (result || !t733_pen_safe_to_enable()) {
        finish(result ? result : -16);
        return false;
    }
    return true;
}

extern "C" bool t733_pen_supply_observed(bool usable)
{
    if (load(state) != Starting) {
        return false;
    }
    int result = usable && !load(stopRequested) ? identify(boardGcc) : -16;
    if (!result && !load(stopRequested)) {
        thread_t thread = THREAD_NULL;
        result = kernel_thread_start(worker, nullptr, &thread);
        if (result == KERN_SUCCESS) {
            thread_deallocate(thread);
            return true;
        }
    }
    finish(result);
    return false;
}

extern "C" void t733_pen_start(uintptr_t gcc)
{
    unsigned enabled = 0;
    unsigned expected = Dormant;
    if (!PE_parse_boot_argn("t733-pen", &enabled, sizeof(enabled)) || enabled != 2 ||
        !gcc || load(stopRequested) ||
        !__atomic_compare_exchange_n(&state, &expected, Starting, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        return;
    }
    PE_parse_boot_argn("t733-touch-transform", &transform, sizeof(transform));
    transform &= 7;
    boardGcc = reinterpret_cast<void *>(gcc);
    store(state, Waiting);
}

extern "C" void t733_pen_display(bool awake)
{
    unsigned old = load(power);
    const unsigned wanted = awake ? 1u : 0u;
    while ((old & 1u) != wanted) {
        const unsigned next = ((old & ~1u) + 2u) | wanted;
        if (__atomic_compare_exchange_n(&power, &old, next, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            signalWorker(0, nullptr);
            break;
        }
    }
}

// A priority shutdown notification may signal the worker but must never
// wait for HID delivery, an I2C transfer or restoration of the GPIOs.
extern "C" void t733_pen_request_stop(void)
{
    store(stopRequested, 1);
    signalWorker(0, nullptr);
}

extern "C" void t733_pen_stop(void)
{
    t733_pen_request_stop();
    for (unsigned i = 0; i < 1200; ++i) {
        if (t733_pen_quiet()) {
            return;
        }
        IOSleep(5);
    }
    printf("T733 pen: stop timeout state=%u\n", load(state));
}

extern "C" void t733_pen_dump(void)
{
    printf("T733 pen: state=%u error=%d awake=%u irq=%u frames=%u discarded=%u other=%u invalid=%u bus=%u hid=%u pauses=%u\n",
        load(state), __atomic_load_n(&lastError, __ATOMIC_ACQUIRE), load(power) & 1,
        t733_tlmm_irq_count(irq), load(stats.frames), load(stats.discarded), load(stats.other),
        load(stats.invalid), load(stats.busErrors), load(stats.hidErrors), load(stats.pauses));
    printf("T733 pen: reports=%u hover=%u contact=%u pressure=%u tilt=%u barrel=%u inverted=%u releases=%u timeouts=%u\n",
        load(stats.reports), load(stats.hover), load(stats.contact), load(stats.pressure), load(stats.tilt),
        load(stats.barrel), load(stats.inverted), load(stats.releases), load(stats.timeouts));
}

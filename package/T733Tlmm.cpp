// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "T733Tlmm.h"
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>

extern "C" IOReturn armcpu_spi_attach(uint32_t intid, bool edge,
    void (*handler)(void *), void *context, uint32_t *readback, uint64_t *router);

namespace {

enum : unsigned {
    kPins = 176,
    kEnable = 1,
    kRaw = 1u << 4,
    kApps = 3u << 5,
};

/* TlmmPin holds one boot-lifetime consumer and its interrupt delivery counters.
 * The controller masks and acknowledges each observed interrupt before calling
 * its consumer. The consumer drains its device on a worker and calls rearm.
 */
struct TlmmPin {
    T733TlmmHandler handler;
    void *context;
    T733TlmmTrigger trigger;
    bool quiesced;
#if __has_include("T733BtPins.inc")
    bool btReserved;
#endif
    uint32_t deliveries;
    uint32_t deferredEdges;
    uint32_t unowned;
};

static TlmmPin pins[kPins];
static IOMemoryMap *mapping;
static uintptr_t base;
static IOSimpleLock *lock;
static uint32_t mapState;
static uint32_t initState;
static uint32_t summaries;
static uint32_t unowned;

// SM5714 has its own open-drain pair. The battery thread is the sole bus
// consumer. Serialize only the handoff and interrupt registration here.
static constexpr unsigned kFuelSda = 12;
static constexpr unsigned kFuelOutput = 1u << 9;
static struct {
    uint32_t config[2], io[2], intr[2];
    bool reserved;
} fuel;

static uint32_t read(unsigned pin, unsigned offset)
{
    uint32_t value = *reinterpret_cast<volatile uint32_t *>(base + pin * 0x1000 + offset);
    __asm__ volatile("dmb oshld" ::: "memory");
    return value;
}

static void write(unsigned pin, unsigned offset, uint32_t value)
{
    *reinterpret_cast<volatile uint32_t *>(base + pin * 0x1000 + offset) = value;
    __asm__ volatile("dsb sy" ::: "memory");
}

static void mask(unsigned pin)
{
    write(pin, 8, read(pin, 8) & ~kEnable);
}

static void ack(unsigned pin)
{
    // Yupik intr_ack_high is false; zero clears the latch.
    write(pin, 12, read(pin, 12) & ~1u);
}

static bool ready(unsigned pin)
{
    return pin < kPins && __atomic_load_n(&initState, __ATOMIC_ACQUIRE) == 2;
}

static void interrupt(void *)
{
    IOSimpleLockLock(lock);
    ++summaries;
    IOSimpleLockUnlock(lock);

    for (unsigned pin = 0; pin < kPins; ++pin) {
        T733TlmmHandler handler = nullptr;
        void *context = nullptr;
        IOSimpleLockLock(lock);
        uint32_t config = read(pin, 8);
        if ((config & kEnable) && (config & (7u << 5)) == kApps && (read(pin, 12) & 1)) {
            mask(pin);
            ack(pin);
            handler = pins[pin].handler;
            context = pins[pin].context;
            if (pins[pin].quiesced) {
                handler = nullptr;
            } else if (handler) {
                ++pins[pin].deliveries;
            } else {
                ++pins[pin].unowned;
                ++unowned;
            }
        }
        IOSimpleLockUnlock(lock);
        if (handler) {
            handler(pin, context);
        }
    }
}

static int mapPins()
{
    uint32_t expected = 0;
    if (!__atomic_compare_exchange_n(&mapState, &expected, 1u, false,
        __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(&mapState, __ATOMIC_ACQUIRE) == 1) {
            IOSleep(1);
        }
        return __atomic_load_n(&mapState, __ATOMIC_ACQUIRE) == 2 ? 0 : -12;
    }

    lock = IOSimpleLockAlloc();
    IODeviceMemory *memory = lock ? IODeviceMemory::withRange(0x0f100000, kPins * 0x1000) : nullptr;
    if (memory) {
        mapping = memory->map(kIOMapAnywhere | kIOMapInhibitCache);
        memory->release();
    }
    if (!mapping || !mapping->getVirtualAddress()) {
        OSSafeReleaseNULL(mapping);
        if (lock) {
            IOSimpleLockFree(lock);
            lock = nullptr;
        }
        __atomic_store_n(&mapState, 3u, __ATOMIC_RELEASE);
        return -12;
    }
    base = mapping->getVirtualAddress();
    __atomic_store_n(&mapState, 2u, __ATOMIC_RELEASE);
    return 0;
}

static int initialize()
{
    int rc = mapPins();
    if (rc) {
        return rc;
    }
    uint32_t expected = 0;
    if (!__atomic_compare_exchange_n(&initState, &expected, 1u, false,
        __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(&initState, __ATOMIC_ACQUIRE) == 1) {
            IOSleep(1);
        }
        return __atomic_load_n(&initState, __ATOMIC_ACQUIRE) == 2 ? 0 : -6;
    }
    uint32_t config = 0;
    uint64_t router = 0;
    IOReturn result = armcpu_spi_attach(240, false, interrupt, nullptr, &config, &router);
    printf("T733 TLMM: summary INTID240 attach=%x config=%x router=%llx\n", result, config, router);
    __atomic_store_n(&initState, result == kIOReturnSuccess ? 2u : 3u, __ATOMIC_RELEASE);
    return result == kIOReturnSuccess ? 0 : -6;
}

static uint32_t fuelInput(unsigned line)
{
    // GPIO input with pull-up and a 2 mA drive setting.
    return (fuel.config[line] & ~0x3ffu) | 3u;
}

} // namespace

extern "C" int t733_tlmm_fuel_prepare(void *)
{
    int rc = mapPins();
    if (rc) {
        return rc;
    }
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    if (fuel.reserved) {
        IOSimpleLockUnlockEnableInterrupt(lock, state);
        return -16;
    }
    for (unsigned line = 0; line < 2; ++line) {
        const unsigned pin = kFuelSda + line;
        fuel.config[line] = read(pin, 0);
        fuel.io[line] = read(pin, 4);
        fuel.intr[line] = read(pin, 8);
        const uint32_t mode = fuel.config[line] & 0x3ffu;
        // Accept the observed QUP03 mux or an already released GPIO.
        if (pins[pin].handler || (fuel.intr[line] & kEnable) ||
            (mode != 7 && mode != 3) || !(fuel.io[line] & 1u)) {
            rc = -16;
        }
    }
    if (!rc) {
        fuel.reserved = true;
        for (unsigned line = 0; line < 2; ++line) {
            write(kFuelSda + line, 0, fuelInput(line));
        }
        if (read(kFuelSda, 0) != fuelInput(0) || read(kFuelSda + 1, 0) != fuelInput(1)) {
            rc = -5;
        }
        for (unsigned line = 0; !rc && line < 2; ++line) {
            const unsigned pin = kFuelSda + line;
            write(pin, 4, fuel.io[line] & ~2u);
            if (read(pin, 0) != fuelInput(line) || (read(pin, 4) & 2u)) {
                rc = -5;
            }
        }
    }
    IOSimpleLockUnlockEnableInterrupt(lock, state);
    if (!rc) {
        IODelay(50);
    }
    printf("T733 fuel: GPIO I2C SDA12=%x->%x SCL13=%x->%x levels=%u/%u result=%d\n",
        fuel.config[0], read(kFuelSda, 0), fuel.config[1], read(kFuelSda + 1, 0),
        read(kFuelSda, 4) & 1u, read(kFuelSda + 1, 4) & 1u, rc);
    return rc;
}

extern "C" void t733_tlmm_fuel_drive(void *, unsigned line, bool low)
{
    if (fuel.reserved && line < 2) {
        write(kFuelSda + line, 0, fuelInput(line) | (low ? kFuelOutput : 0u));
    }
}

extern "C" int t733_tlmm_fuel_read(void *, unsigned line)
{
    return fuel.reserved && line < 2 ? static_cast<int>(read(kFuelSda + line, 4) & 1u) : -22;
}

extern "C" int t733_tlmm_fuel_restore(void)
{
    if (!fuel.reserved) {
        return 0;
    }
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    bool owned = true;
    for (unsigned line = 0; line < 2; ++line) {
        const unsigned pin = kFuelSda + line;
        if (pins[pin].handler || read(pin, 8) != fuel.intr[line] || read(pin, 0) != fuelInput(line)) {
            owned = false;
        }
    }
    if (owned) {
        for (unsigned line = 0; line < 2; ++line) {
            const unsigned pin = kFuelSda + line;
            write(pin, 4, (read(pin, 4) & ~2u) | (fuel.io[line] & 2u));
            write(pin, 0, fuel.config[line]);
            if (read(pin, 0) != fuel.config[line] || ((read(pin, 4) ^ fuel.io[line]) & 2u)) {
                owned = false;
            }
        }
    }
    fuel.reserved = !owned;
    IOSimpleLockUnlockEnableInterrupt(lock, state);
    return owned ? 0 : -5;
}

extern "C" int t733_tlmm_irq_register(unsigned pin, T733TlmmTrigger trigger,
    T733TlmmHandler handler, void *context)
{
    if (pin >= kPins || !handler || trigger > T733_TLMM_EDGE_BOTH) {
        return -22;
    }
    int result = initialize();
    if (result) {
        return result;
    }
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    if (fuel.reserved && (pin == kFuelSda || pin == kFuelSda + 1)) {
        IOSimpleLockUnlockEnableInterrupt(lock, state);
        return -16;
    }
#if __has_include("T733BtPins.inc")
    // The radio owner can sleep while sequencing supply requests. Keep
    // a late interrupt consumer from remuxing any of its reserved pins.
    if (pins[pin].btReserved) {
        IOSimpleLockUnlockEnableInterrupt(lock, state);
        return -16;
    }
#endif
    if (pins[pin].handler) {
        IOSimpleLockUnlockEnableInterrupt(lock, state);
        return -16;
    }
    mask(pin);
    write(pin, 0, read(pin, 0) & ~((15u << 2) | (1u << 9)));
    uint32_t config = (read(pin, 8) & ~0xffu) | kApps | kRaw;
    switch (trigger) {
        case T733_TLMM_LEVEL_LOW:
            break;
        case T733_TLMM_LEVEL_HIGH:
            config |= 1u << 1;
            break;
        case T733_TLMM_EDGE_FALLING:
            config |= (2u << 2) | (1u << 1);
            break;
        case T733_TLMM_EDGE_RISING:
            config |= (1u << 2) | (1u << 1);
            break;
        case T733_TLMM_EDGE_BOTH:
            config |= (3u << 2) | (1u << 1);
            break;
    }
    write(pin, 8, config);
    ack(pin);
    pins[pin].trigger = trigger;
    pins[pin].context = context;
    pins[pin].handler = handler;
    IOSimpleLockUnlockEnableInterrupt(lock, state);
    printf("T733 TLMM: GPIO%u registered trigger=%u config=%x\n", pin, trigger, config);
    return 0;
}

extern "C" void t733_tlmm_irq_mask(unsigned pin)
{
    if (!ready(pin)) {
        return;
    }
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    if (pins[pin].handler) {
        mask(pin);
    }
    IOSimpleLockUnlockEnableInterrupt(lock, state);
}

extern "C" bool t733_tlmm_irq_quiesce(unsigned pin, T733TlmmHandler owner)
{
    if (!ready(pin) || !owner) {
        return false;
    }
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    bool masked = false;
    TlmmPin &entry = pins[pin];
    if (entry.handler == owner) {
        entry.quiesced = true;
        const uint32_t config = read(pin, 8);
        if ((config & (7u << 5)) == kApps) {
            write(pin, 8, config & ~kEnable);
            masked = read(pin, 8) == (config & ~kEnable);
        }
    }
    IOSimpleLockUnlockEnableInterrupt(lock, state);
    return masked;
}

extern "C" void t733_tlmm_irq_ack(unsigned pin)
{
    if (!ready(pin)) {
        return;
    }
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    if (pins[pin].handler) {
        ack(pin);
    }
    IOSimpleLockUnlockEnableInterrupt(lock, state);
}

extern "C" bool t733_tlmm_irq_rearm(unsigned pin)
{
    if (!ready(pin)) {
        return false;
    }
    T733TlmmHandler handler = nullptr;
    void *context = nullptr;
    bool armed = false;
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    TlmmPin &entry = pins[pin];
    if (entry.handler && !entry.quiesced) {
        mask(pin);
        bool level = (read(pin, 4) & 1) != 0;
        bool edge = entry.trigger >= T733_TLMM_EDGE_FALLING;
        if (edge && (read(pin, 12) & 1)) {
            ack(pin);
            ++entry.deliveries;
            ++entry.deferredEdges;
            handler = entry.handler;
            context = entry.context;
            armed = true;
        } else if (edge || (entry.trigger == T733_TLMM_LEVEL_LOW ? level : !level)) {
            if (!edge) {
                ack(pin);
            }
            write(pin, 8, read(pin, 8) | kRaw | kEnable);
            armed = true;
        }
    }
    IOSimpleLockUnlockEnableInterrupt(lock, state);
    if (handler) {
        handler(pin, context);
    }
    return armed;
}

extern "C" int t733_tlmm_level(unsigned pin)
{
    return ready(pin) ? static_cast<int>(read(pin, 4) & 1) : -1;
}

extern "C" uint32_t t733_tlmm_irq_count(unsigned pin)
{
    if (!ready(pin)) {
        return 0;
    }
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    uint32_t count = pins[pin].deliveries;
    IOSimpleLockUnlockEnableInterrupt(lock, state);
    return count;
}

extern "C" void t733_tlmm_dump_stats(void)
{
    if (!ready(0)) {
        printf("T733 TLMM: unavailable state=%u\n", __atomic_load_n(&initState, __ATOMIC_ACQUIRE));
        return;
    }
    struct Snapshot {
        uint32_t deliveries, deferred, unowned, config, pending, level;
        bool registered;
    };
    Snapshot *snapshot = static_cast<Snapshot *>(IOMalloc(sizeof(Snapshot) * kPins));
    if (!snapshot) {
        printf("T733 TLMM: snapshot allocation failed\n");
        return;
    }
    IOInterruptState state = IOSimpleLockLockDisableInterrupt(lock);
    uint32_t summaryCount = summaries;
    uint32_t unownedCount = unowned;
    for (unsigned pin = 0; pin < kPins; ++pin) {
        snapshot[pin] = {pins[pin].deliveries, pins[pin].deferredEdges, pins[pin].unowned,
            read(pin, 8), read(pin, 12) & 1, read(pin, 4) & 1, pins[pin].handler != nullptr};
    }
    IOSimpleLockUnlockEnableInterrupt(lock, state);
    printf("T733 TLMM: summary=%u unowned=%u\n", summaryCount, unownedCount);
    for (unsigned pin = 0; pin < kPins; ++pin) {
        const Snapshot &s = snapshot[pin];
        if (s.registered || s.unowned) {
            printf("T733 TLMM: pin=%u registered=%u delivered=%u deferred=%u unowned=%u masked=%u pending=%u level=%u config=%x\n",
                pin, s.registered, s.deliveries, s.deferred, s.unowned,
                !(s.config & kEnable), s.pending, s.level, s.config);
        }
    }
    IOFree(snapshot, sizeof(Snapshot) * kPins);
}

#if __has_include("T733BtPins.inc")
#include "T733BtPins.inc"
#endif

#if __has_include("T733AmpPins.inc")
#include "T733AmpPins.inc"
#endif

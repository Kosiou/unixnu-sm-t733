// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "T733FuelGauge.h"
#include "T733Tlmm.h"
#include "T733WorkerStop.h"
#if __has_include("T733Adc7Info.h")
#include "T733Adc7Info.h"
#endif
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSSymbol.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>

extern "C" {
#ifdef T733_ADC7_CELL
unsigned t733_battery_client(void);
#endif
void t733_battery_static_init(void) __asm__("__GLOBAL__sub_I_T733Battery.cpp");
extern kmod_info_t g_kernel_kmod_info;
}

// BatteryInterrupt records worker wakeups for the shared SM5714 GPIO54 source.
// T733Tlmm owns masking and dispatch; the worker drains I2C status before rearm.
struct BatteryInterrupt {
    bool attached;
    uint32_t pending;
};

static BatteryInterrupt batteryInterrupt;
static T733WorkerStop batteryStop;
static constexpr unsigned kBatteryGPIO = 54;

static void batteryInterruptHandler(unsigned, void *)
{
    __atomic_store_n(&batteryInterrupt.pending, 1u, __ATOMIC_RELEASE);
    thread_wakeup(reinterpret_cast<event_t>(&batteryInterrupt.pending));
}

static bool attachBatteryInterrupt(void)
{
    if (batteryInterrupt.attached) {
        return true;
    }
    int result = t733_tlmm_irq_register(kBatteryGPIO, T733_TLMM_LEVEL_LOW,
        batteryInterruptHandler, nullptr);
    batteryInterrupt.attached = result == 0;
    printf("T733 battery: GPIO54 TLMM register=%d level=%d\n",
        result, t733_tlmm_level(kBatteryGPIO));
    return batteryInterrupt.attached;
}

static void maskBatteryInterrupt(void)
{
    t733_tlmm_irq_mask(kBatteryGPIO);
}

static bool rearmBatteryInterrupt(void)
{
    return t733_tlmm_irq_rearm(kBatteryGPIO);
}

// T733Battery publishes SM5714 measurements through the native power-source API.
// Its boot-lifetime worker owns the service and performs every hardware read and
// property update serially. powerd consumes the registry and change notifications.
class T733Battery : public IOPMPowerSource {
    OSDeclareDefaultStructors(T733Battery)

    uint32_t sampleCount;
    uint32_t incompleteSamples, missingPowerSamples;
    uint32_t lastValid;
    bool published;
    uint8_t lastPowerState;
#ifdef T733_ADC7_CELL
    mutable uint32_t temperatureReads[4];
    uint32_t temperatureVisible;

    void observeRead(unsigned offset) const
    {
        const unsigned caller = t733_battery_client();
        if (caller == 1 || caller == 2)
            __atomic_fetch_add(&temperatureReads[offset + caller - 1], 1u, __ATOMIC_RELAXED);
    }

    void clearTemperature()
    {
        const char *key = kIOPMPSBatteryTemperatureKey;
        __atomic_store_n(&temperatureVisible, 0u, __ATOMIC_RELEASE);
        if (properties->getObject(key) || getProperty(key)) {
            properties->removeObject(key);
            removeProperty(key);
            settingsChangedSinceUpdate = true;
            if (!batteryStop.stopping()) updateStatus();
        }
    }

    bool publishTemperature(int32_t centiC)
    {
        const char *key = kIOPMPSBatteryTemperatureKey;
        const auto value = static_cast<uint32_t>(centiC);
        setNumber(key, value);
        auto *cached = OSDynamicCast(OSNumber, properties->getObject(key));
        if (!cached || cached->numberOfBits() != 32 || cached->unsigned32BitValue() != value)
            return false;
        updateStatus();
        OSObject *object = IOPMPowerSource::copyProperty(key);
        const auto *number = OSDynamicCast(OSNumber, object);
        const bool ok = number && number->numberOfBits() == 32 && number->unsigned32BitValue() == value;
        OSSafeReleaseNULL(object);
        if (ok) __atomic_store_n(&temperatureVisible, 1u, __ATOMIC_RELEASE);
        return ok;
    }
#endif

    void setValue(const char *name, OSObject *value)
    {
        const OSSymbol *key = OSSymbol::withCString(name);
        if (key) {
            setPSProperty(key, value);
            key->release();
        }
    }

    void setNumber(const char *name, uint32_t value)
    {
        OSNumber *number = OSNumber::withNumber(value, 32);
        if (number) {
            setValue(name, number);
            number->release();
        }
    }

    void setBoolean(const char *name, bool value)
    {
        setValue(name, value ? kOSBooleanTrue : kOSBooleanFalse);
    }

public:
#ifdef T733_ADC7_CELL
    using IOPMPowerSource::copyProperty;
    OSObject *copyProperty(const char *key) const override
    {
        auto *value = IOPMPowerSource::copyProperty(key);
        if (value && key && !strcmp(key, kIOPMPSBatteryTemperatureKey)) observeRead(0);
        return value;
    }

    bool serializeProperties(OSSerialize *serializer) const override
    {
        const bool visible = __atomic_load_n(&temperatureVisible, __ATOMIC_ACQUIRE);
        const bool ok = IOPMPowerSource::serializeProperties(serializer);
        if (ok && visible && __atomic_load_n(&temperatureVisible, __ATOMIC_ACQUIRE)) observeRead(2);
        return ok;
    }

    // This is a board-specific read-only property, independent of the
    // gauge and of the charging or power-management policy. Never retain
    // a previous value if the next measurement or publication fails.
    void updateCell(const T733FuelGaugeSample *source)
    {
        constexpr const char *key = "T733CellTemperatureDeciC";
        if (!source) {
            if (getProperty(key)) removeProperty(key);
            clearTemperature();
            return;
        }
        T733CellReading cell {};
        if (!t733_adc7_cell(&cell)) return;
        if (batteryStop.stopping()) {
            removeProperty(key);
            clearTemperature();
            return;
        }
        bool confirmed = false;
        if (cell.valid && !__atomic_load_n(&batteryInterrupt.pending, __ATOMIC_ACQUIRE) &&
            setProperty(key, uint64_t(uint32_t(cell.deciC)), 32)) {
            OSObject *object = copyProperty(key);
            OSNumber *number = OSDynamicCast(OSNumber, object);
            confirmed = number && number->numberOfBits() == 32 &&
                number->unsigned32BitValue() == uint32_t(cell.deciC);
            OSSafeReleaseNULL(object);
        }
        if (!confirmed) removeProperty(key);
        printf("T733 battery: cell seq=%u gauge=%u valid=%u confirmed=%u\n",
            cell.sequence, sampleCount, unsigned(cell.valid), unsigned(confirmed));
        // 21H461 powerd's Temperature bands are 2500, 3500 and 4000.
        // Expose only the pack NTC, with the signed 32-bit CFNumber ABI.
        const int32_t centiC = confirmed ? cell.deciC * 10 : 0;
        const bool system = confirmed && !batteryStop.stopping() &&
            !__atomic_load_n(&batteryInterrupt.pending, __ATOMIC_ACQUIRE) && publishTemperature(centiC);
        if (!system) clearTemperature();
        printf("T733 power: seq=%u published=%u centic=%d reads=%u/%u tables=%u/%u\n",
            cell.sequence, unsigned(system), system ? centiC : 0,
            __atomic_load_n(&temperatureReads[0], __ATOMIC_RELAXED),
            __atomic_load_n(&temperatureReads[1], __ATOMIC_RELAXED),
            __atomic_load_n(&temperatureReads[2], __ATOMIC_RELAXED),
            __atomic_load_n(&temperatureReads[3], __ATOMIC_RELAXED));
        if (confirmed && !batteryStop.stopping() &&
            !__atomic_load_n(&batteryInterrupt.pending, __ATOMIC_ACQUIRE)) {
            t733_charger_observe(cell.sequence, source);
        }
    }
#endif

    bool init(void) override
    {
        if (!IOPMPowerSource::init()) {
            return false;
        }
        sampleCount = 0;
        incompleteSamples = missingPowerSamples = lastValid = 0;
        published = false;
        lastPowerState = 0xff;
#ifdef T733_ADC7_CELL
        temperatureVisible = 0;
        for (auto &value : temperatureReads) value = 0;
#endif
        setName("T733Battery");
        setProperty("Built-In", kOSBooleanTrue);
        setProperty("DeviceName", "SM5714 Battery");
        setProperty("T733CapacityUnit", "percent");
        setTimeRemaining(-1);
        return true;
    }

    void acceptSample(const T733FuelGaugeSample &sample, int result)
    {
        const uint32_t required = T733_FG_SOC | T733_FG_CHARGER_STATUS;
        const uint32_t all = required | T733_FG_VOLTAGE | T733_FG_CURRENT |
            T733_FG_TEMPERATURE | T733_FG_CYCLE;
        const bool current = (sample.valid & required) == required;
        bool firstPublication = false;
        bool powerChanged = false;
        ++sampleCount;
        if (result || (sample.valid & all) != all) {
            ++incompleteSamples;
        }
        if (!current) {
            ++missingPowerSamples;
        }

        if (sample.valid & T733_FG_SOC) {
            // powerd calculates the percentage from current/max. mAh is unavailable.
            setCurrentCapacity(static_cast<unsigned>(sample.soc_permille) / 10);
            setMaxCapacity(100);
            setNumber("T733StateOfChargePermille", static_cast<uint32_t>(sample.soc_permille));
            setAtWarnLevel(sample.soc_permille <= 150);
            setAtCriticalLevel(sample.soc_permille <= 50);
        }
        if (sample.valid & T733_FG_VOLTAGE) {
            setVoltage(static_cast<unsigned>(sample.voltage_mv));
        }
        if (sample.valid & T733_FG_CURRENT) {
            setAmperage(sample.current_ma);
            setNumber("InstantAmperage", static_cast<uint32_t>(sample.current_ma));
        }
        if (sample.valid & T733_FG_CHARGER_STATUS) {
            uint8_t state = sample.external_power | (sample.charging << 1) |
                (sample.full << 2) | (sample.battery_present << 3);
            powerChanged = state != lastPowerState;
            lastPowerState = state;
            setBatteryInstalled(sample.battery_present);
            setExternalConnected(sample.external_power);
            setBoolean("AppleRawExternalConnected", sample.external_power);
            setIsCharging(sample.charging);
            setBoolean("FullyCharged", sample.full);
        }
        if (sample.valid & T733_FG_TEMPERATURE) {
            setNumber("T733GaugeTemperatureDeciC", static_cast<uint32_t>(sample.gauge_temperature_deci_c));
        }
        if (sample.valid & T733_FG_CYCLE) {
            // The SM5714 register only supplies the low eight bits of its counter.
            setNumber("T733GaugeCycleCountLow8", sample.cycle_count);
        }

        setNumber("T733SampleValidFields", sample.valid);
        setNumber("T733ReadError", static_cast<uint32_t>(result));
        setBoolean("T733SampleCurrent", current);
        if (result || !current) {
            const OSSymbol *error = OSSymbol::withCString("SM5714ReadIncomplete");
            if (error) {
                setErrorCondition(const_cast<OSSymbol *>(error));
                error->release();
            }
        } else if (properties->getObject(errorConditionKey)) {
            properties->removeObject(errorConditionKey);
            removeProperty(errorConditionKey);
            settingsChangedSinceUpdate = true;
        }

        // Partial reads update only their valid fields; previous measurements survive.
        updateStatus();
        // Do not combine the state of charge from one failed read with a
        // charger state from another when first publishing the service.
        if (!published && current) {
            registerService();
            published = true;
            firstPublication = true;
            printf("T733 battery: IOPMPowerSource registered current=%u max=%u installed=%u\n",
                currentCapacity(), maxCapacity(), batteryInstalled());
        }
        if (sampleCount == 1 || firstPublication || powerChanged || lastValid != sample.valid ||
            !(sampleCount % 12)) {
            printf("T733 battery: quality sample=%u incomplete=%u missing-power=%u\n",
                sampleCount, incompleteSamples, missingPowerSamples);
            printf("T733 battery: sample=%u valid=%x result=%d published=%u soc_permille=%d voltage_mv=%d current_ma=%d external=%u charging=%u full=%u present=%u retained_percent=%u\n",
                sampleCount, sample.valid, result, published,
                sample.valid & T733_FG_SOC ? sample.soc_permille : -1,
                sample.valid & T733_FG_VOLTAGE ? sample.voltage_mv : -1,
                sample.valid & T733_FG_CURRENT ? sample.current_ma : 0,
                sample.external_power, sample.charging, sample.full,
                sample.battery_present, currentCapacity());
        }
        lastValid = sample.valid;
    }
};

OSDefineMetaClassAndStructors(T733Battery, IOPMPowerSource)

static void batteryWorker(void *, wait_result_t)
{
    OSDictionary *matching = IOService::resourceMatching("IOBSD");
    IOService *provider = matching ? IOService::waitForMatchingService(matching, 60000000000ULL) : nullptr;
    OSSafeReleaseNULL(matching);
    if (!provider) {
        printf("T733 battery: IOBSD unavailable\n");
        thread_terminate(current_thread());
        return;
    }
    if (batteryStop.stopping()) {
        provider->release();
        thread_terminate(current_thread());
        return;
    }

    void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!handle) {
        provider->release();
        thread_terminate(current_thread());
        return;
    }
    t733_battery_static_init();
    if (OSMetaClass::postModLoad(handle) != kOSReturnSuccess) {
        provider->release();
        thread_terminate(current_thread());
        return;
    }

    T733Battery *battery = new T733Battery;
    bool attached = battery && battery->init() && battery->attach(provider);
    if (!attached || !battery->start(provider)) {
        printf("T733 battery: power-source start failed\n");
        if (attached) {
            battery->detach(provider);
        }
        OSSafeReleaseNULL(battery);
        provider->release();
        thread_terminate(current_thread());
        return;
    }
    provider->release();

    const bool watching = batteryStop.watch(batteryInterrupt.pending);
    printf("T733 battery: shutdown observer=%u\n", watching);
    bool initialized = false;
    bool irqConfigured = false;
    unsigned attempts = 0;
    unsigned irqAttempts = 0;
    uint32_t lastIRQCount = 0;
    unsigned drainFailures = 0;
    while (!batteryStop.stopping()) {
        __atomic_exchange_n(&batteryInterrupt.pending, 0u, __ATOMIC_ACQ_REL);
        if (!initialized) {
            int result = t733_fuel_gauge_init();
            ++attempts;
            initialized = result == 0;
            if (initialized || attempts == 1 || !(attempts % 12)) {
                printf("T733 battery: hardware init=%d attempt=%u\n", result, attempts);
            }
            if (!initialized) {
                batteryStop.wait(5000);
                continue;
            }
        }

        if (batteryStop.stopping()) {
            break;
        }
        if (!irqConfigured) {
            ++irqAttempts;
            if (attachBatteryInterrupt() && !batteryStop.stopping()) {
                int result = t733_fuel_gauge_irq_setup();
                irqConfigured = result == 0;
                if (irqConfigured || irqAttempts == 1 || !(irqAttempts % 12)) {
                    printf("T733 battery: SM5714 IRQ setup=%d attempt=%u\n", result, irqAttempts);
                }
            }
        }

        if (batteryStop.stopping()) {
            break;
        }
        T733FuelGaugeIRQ irq = {};
        int drainResult = 0;
        if (irqConfigured) {
            maskBatteryInterrupt();
            drainResult = t733_fuel_gauge_irq_drain(&irq);
        }

        if (batteryStop.stopping()) {
            break;
        }
        T733FuelGaugeSample sample = {};
        int result = t733_fuel_gauge_read(&sample);
        if (batteryStop.stopping()) {
            break;
        }
        battery->acceptSample(sample, result);

        if (batteryStop.stopping()) {
            break;
        }
        unsigned waitMilliseconds = 5000;
        if (irqConfigured) {
            bool armed = !drainResult && rearmBatteryInterrupt();
            uint32_t count = t733_tlmm_irq_count(kBatteryGPIO);

            if (!armed) {
                ++drainFailures;
                // Drain short interrupt bursts promptly. A stuck line must
                // not keep the entire SMBus polling at four cycles per second.
                if (drainFailures <= 20) {
                    waitMilliseconds = 250;
                }
            } else {
                drainFailures = 0;
            }
            if (irq.source_seen || count != lastIRQCount || drainFailures == 1 ||
                (drainFailures && !(drainFailures % 20))) {
                printf("T733 battery: IRQ count=%u source=%x remaining=%x charger=%02x/%02x/%02x/%02x/%02x muic=%02x/%02x fg=%04x drain=%d armed=%u retries=%u\n",
                    count, irq.source_seen, irq.source_remaining,
                    irq.charger[0], irq.charger[1], irq.charger[2], irq.charger[3], irq.charger[4],
                    irq.muic[0], irq.muic[1], irq.fuel_gauge, drainResult, armed, drainFailures);
            }
            lastIRQCount = count;
        }
#ifdef T733_ADC7_CELL
        // Keep the extra PMIC work outside the masked SM5714 interval.
        // Avoid delaying a burst of battery IRQs while the line drains.
        if (!batteryStop.stopping()) {
            const bool ready = !drainFailures && !result && (sample.valid & T733_FG_CHARGER_STATUS) &&
                sample.battery_present && !__atomic_load_n(&batteryInterrupt.pending, __ATOMIC_ACQUIRE);
            battery->updateCell(ready ? &sample : nullptr);
        }
#endif
        batteryStop.wait(waitMilliseconds);
    }

#ifdef T733_ADC7_CELL
    battery->updateCell(nullptr);
#endif
    // No more transfers or registry updates. Retain the published source,
    // the released bus and the charger settings through platform power-off.
    const bool masked = batteryInterrupt.attached &&
        t733_tlmm_irq_quiesce(kBatteryGPIO, batteryInterruptHandler);
    printf("T733 battery: shutdown irq=%u masked=%u initialized=%u\n",
        batteryInterrupt.attached, masked, initialized);
    thread_terminate(current_thread());
}

extern "C" void t733_battery_start(void)
{
    unsigned enabled = 0;
    if (!PE_parse_boot_argn("t733-battery", &enabled, sizeof(enabled)) || enabled != 1) {
        return;
    }
    static unsigned started;
    if (__atomic_exchange_n(&started, 1u, __ATOMIC_ACQ_REL)) {
        return;
    }

    thread_t thread = THREAD_NULL;
    kern_return_t result = kernel_thread_start(batteryWorker, nullptr, &thread);
    if (result == KERN_SUCCESS) {
        thread_deallocate(thread);
    } else {
        printf("T733 battery: worker start failed=%d\n", result);
    }
}

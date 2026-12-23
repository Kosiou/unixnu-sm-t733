// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "T733FuelGauge.h"
#include "T733Tlmm.h"
#include "NativeGeniI2c.h"
#include <IOKit/IOLib.h>
#include <sys/reboot.h>

namespace {

// The selected stock DTS assigns SM5714 to SE3, using TLMM GPIO12/13.
// QUP03 IO0 is SDA and IO1 is SCL; the GPIO output latch stays low.
enum : unsigned {
    kFuelGaugeAddress = 0x71,
    kChargerAddress = 0x49,
    kMuicAddress = 0x25,
    kBusHz = 50000,
    kClockTimeoutUs = 1000,
    kIRQSourceMuic = 1u << 0,
    kIRQSourceCharger = 1u << 1,
    kIRQSourceFuelGauge = 1u << 2,
    kIRQSources = kIRQSourceMuic | kIRQSourceCharger | kIRQSourceFuelGauge,
    kFuelGaugeIRQMask = 0x04,
    kFuelGaugeIRQLock = 1u << 7,
};

// The battery worker alone issues commands on this host, including the
// two STOP-separated messages of an SRAM read. No charger configuration
// or gauge calibration commands are added by the bus adapter.
struct FuelGaugeBus {
    NativeGeniI2c *host;
    uint16_t deviceID;
    int handoffError;
    bool ready;
};

static FuelGaugeBus bus;

static int readRegister(uint8_t address, uint8_t reg, uint8_t *data, unsigned length)
{
    return native_geni_i2c_write_read(bus.host, address, &reg, 1, data, length);
}

static int readWord(uint8_t reg, uint16_t &value)
{
    uint8_t bytes[2] = {};
    int result = readRegister(kFuelGaugeAddress, reg, bytes, 2);
    value = static_cast<uint16_t>(bytes[0] | (bytes[1] << 8));
    return result;
}

static int writeRegister(uint8_t address, uint8_t reg, const uint8_t *data,
    unsigned length)
{
    // All writes are a register selector and a single byte or little-endian word.
    if (!data || !length || length > 2) {
        return -22;
    }
    uint8_t command[3] = {reg, data[0], static_cast<uint8_t>(length == 2 ? data[1] : 0)};
    return native_geni_i2c_write(bus.host, address, command, length + 1);
}

static int writeGaugeIRQMask(uint16_t mask)
{
    const uint8_t bytes[] = {static_cast<uint8_t>(mask),
        static_cast<uint8_t>(mask >> 8)};
    return writeRegister(kFuelGaugeAddress, kFuelGaugeIRQMask, bytes, sizeof(bytes));
}

static int readSram(uint16_t address, uint16_t &value)
{
    // 0x8c selects the read address. Never use the 0x8e/0x8f SRAM write ports.
    const uint8_t bytes[] = {static_cast<uint8_t>(address), static_cast<uint8_t>(address >> 8)};
    int result = writeRegister(kFuelGaugeAddress, 0x8c, bytes, sizeof(bytes));
    return result ? result : readWord(0x8d, value);
}

static bool recordResult(int result, int &firstError)
{
    if (result && !firstError) {
        firstError = result;
    }
    return result == 0;
}

static int readIRQGroups(uint8_t source, T733FuelGaugeIRQ &irq)
{
    int firstError = 0;
    irq.source_seen |= source;
    if (source & kIRQSourceCharger) {
        uint8_t status[5] = {};
        if (recordResult(readRegister(kChargerAddress, 0x01, status,
            sizeof(status)), firstError)) {
            for (unsigned index = 0; index < sizeof(status); ++index) {
                irq.charger[index] |= status[index];
            }
        }
    }
    if (source & kIRQSourceMuic) {
        uint8_t status[2] = {};
        if (recordResult(readRegister(kMuicAddress, 0x01, status,
            sizeof(status)), firstError)) {
            for (unsigned index = 0; index < sizeof(status); ++index) {
                irq.muic[index] |= status[index];
            }
        }
    }
    if (source & kIRQSourceFuelGauge) {
        uint16_t mask = 0;
        if (recordResult(readWord(kFuelGaugeIRQMask, mask), firstError)) {
            mask &= ~kFuelGaugeIRQLock;
            if (recordResult(writeGaugeIRQMask(mask | kFuelGaugeIRQLock), firstError)) {
                uint16_t status = 0;
                if (recordResult(readWord(0x02, status), firstError)) {
                    irq.fuel_gauge |= status;
                }
            }
            // Unlock even if the preceding write or read failed on the bus.
            recordResult(writeGaugeIRQMask(mask), firstError);
        }
    }
    return firstError;
}

static int setIRQMasks(bool enable)
{
    // CHG: VBUS good/UVLO/OVP, battery presence, charging, top-off and done.
    const uint8_t charger[] = {static_cast<uint8_t>(enable ? 0xf8 : 0xff),
        static_cast<uint8_t>(enable ? 0x93 : 0xff), 0xff, 0xff, 0xff};
    // MUIC: VBUS/RID detach, charger type and VBUS voltage update.
    const uint8_t muic[] = {static_cast<uint8_t>(enable ? 0xed : 0xff),
        static_cast<uint8_t>(enable ? 0xfb : 0xff)};
    int firstError = 0;
    for (unsigned index = 0; index < sizeof(charger); ++index) {
        recordResult(writeRegister(kChargerAddress, 0x07 + index,
            &charger[index], 1), firstError);
    }
    for (unsigned index = 0; index < sizeof(muic); ++index) {
        recordResult(writeRegister(kMuicAddress, 0x03 + index,
            &muic[index], 1), firstError);
    }
    uint16_t gaugeMask = 0;
    if (recordResult(readWord(kFuelGaugeIRQMask, gaugeMask), firstError)) {
        gaugeMask = (gaugeMask | 0x000f) & ~kFuelGaugeIRQLock;
        recordResult(writeGaugeIRQMask(gaugeMask), firstError);
    }
    return firstError;
}

} // namespace

extern "C" int t733_fuel_gauge_irq_setup(void)
{
    int result = t733_fuel_gauge_init();
    if (result) {
        return result;
    }
    result = setIRQMasks(false);
    if (result) {
        return result;
    }
    T733FuelGaugeIRQ initial = {};
    result = readIRQGroups(kIRQSources, initial);
    if (!result) {
        result = setIRQMasks(true);
    }
    if (result) {
        (void)setIRQMasks(false);
    }
    return result;
}

extern "C" int t733_fuel_gauge_irq_drain(struct T733FuelGaugeIRQ *irq)
{
    if (!irq) {
        return -22;
    }
    bzero(irq, sizeof(*irq));
    if (!bus.ready) {
        return -19;
    }
    for (unsigned pass = 0; pass <= 4; ++pass) {
        int result = readRegister(kChargerAddress, 0x00, &irq->source_remaining, 1);
        if (result) {
            return result;
        }
        if (!irq->source_remaining) {
            return 0;
        }
        if (irq->source_remaining & ~kIRQSources) {
            return -5;
        }
        if (pass == 4) {
            return -35;
        }
        ++irq->passes;
        result = readIRQGroups(irq->source_remaining, *irq);
        if (result) {
            return result;
        }
    }
    return -35;
}

extern "C" int t733_fuel_gauge_init(void)
{
    if (bus.ready) {
        return 0;
    }
    if (bus.handoffError) {
        return bus.handoffError;
    }
    if (!bus.host) {
        NativeGeniI2cConfig config = {};
        config.busHz = kBusHz;
        config.timeoutUs = kClockTimeoutUs;
        config.gpioPrepare = t733_tlmm_fuel_prepare;
        config.gpioDriveLow = t733_tlmm_fuel_drive;
        config.gpioRead = t733_tlmm_fuel_read;
        int result = native_geni_i2c_start_gpio(&config, &bus.host);
        if (result) {
            bus.handoffError = t733_tlmm_fuel_restore();
        }
        printf("T733 fuel: GPIO host hz=%u timeout-us=%u start=%d restore=%d\n",
            kBusHz, kClockTimeoutUs, result, bus.handoffError);
        if (result) {
            return bus.handoffError ? bus.handoffError : result;
        }
    }

    uint8_t chargerID = 0;
    int result = readRegister(kChargerAddress, 0x50, &chargerID, 1);
    if (!result && (chargerID & 7) != 1) {
        result = -19;
    }
    if (!result) {
        result = readWord(0x00, bus.deviceID);
    }
    if (!result && bus.deviceID >= 0xff) {
        result = -19;
    }
    printf("T733 fuel: charger-id=%x gauge-id=%x result=%d lines=%d/%d\n",
        chargerID, bus.deviceID, result, t733_tlmm_fuel_read(nullptr, 0), t733_tlmm_fuel_read(nullptr, 1));
    bus.ready = result == 0;
    return result;
}

extern "C" void t733_charger_observe(uint32_t sequence, const T733FuelGaugeSample *sample)
{
    // SM5714 charger at 0x49. Only the settings below and STATUS1/2
    // are read. In particular, stay clear of the interrupt group at 0x01.
    static bool disabled;
    if (disabled || !bus.ready || !sequence || !sample ||
        !(sample->valid & T733_FG_CHARGER_STATUS) || get_system_inshutdown()) return;
    int rc = 0;
    bool changed = false;
    uint8_t before[7] {};
    constexpr uint8_t mask[] = {0x48, 0x0f, 0x7f, 0xff, 0x3f, 0x1f, 7};
    for (unsigned pass = 0; pass < 2; ++pass) {
        uint8_t v[7] {}, status[2] {};
        if (get_system_inshutdown()) return;
        rc = readRegister(kChargerAddress, 0x13, v, 3);
        if (!rc) rc = readRegister(kChargerAddress, 0x18, v + 3, 1);
        if (!rc) rc = readRegister(kChargerAddress, 0x1a, v + 4, 2);
        if (!rc) rc = readRegister(kChargerAddress, 0x22, v + 6, 1);
        if (!rc) rc = readRegister(kChargerAddress, 0x0d, status, 2);
        if (get_system_inshutdown()) return;
        if (rc) break;
        changed = status[0] != sample->charger_status1 || status[1] != sample->charger_status2;
        for (unsigned i = 0; i < sizeof(v); ++i) {
            if (!pass) before[i] = v[i] & mask[i];
            else if (before[i] != (v[i] & mask[i])) changed = true;
        }
        if (changed) break;
    }
    if (rc || changed) {
        disabled = rc != 0;
        printf("T733 charge: seq=%u rc=%d disabled=%u\n", sequence, changed ? -11 : rc, unsigned(disabled));
        return;
    }
    // These are programmed limits, not battery current, PD negotiation
    // or a request to apply a particular charging profile.
    const unsigned input = 100u + 25u * before[2];
    const unsigned fast = before[3] <= 7 ? 109u : before[3] >= 224 ? 3500u :
        (109375u + 15625u * (before[3] - 7u)) / 1000u;
    const unsigned code = before[4];
    const unsigned voltage = code < 4 ? 3700 + 50 * code :
        code < 6 ? 3900 + 100 * (code - 4) : 4050 + 10 * (code - 6);
    const unsigned topoff = before[5] >= 28 ? 800u : 100u + 25u * before[5];
    printf("T733 charge: seq=%u rc=0 mode=%u q4=%u aicl=%u wdt=%u input_ma=%u fast_ma=%u float_mv=%u topoff_ma=%u\n",
        sequence, unsigned(before[1]), unsigned((before[0] >> 3) & 1), unsigned(before[0] >> 6),
        unsigned(before[6] & 1), input, fast, voltage, topoff);
}

extern "C" int t733_fuel_gauge_read(struct T733FuelGaugeSample *sample)
{
    if (!sample) {
        return -22;
    }
    bzero(sample, sizeof(*sample));
    int result = t733_fuel_gauge_init();
    if (result) {
        return result;
    }
    sample->device_id = bus.deviceID;
    int firstError = 0;
    uint8_t status1 = 0, status2 = 0;
    bool chargerValid = recordResult(readRegister(kChargerAddress, 0x0d, &status1, 1), firstError);
    chargerValid &= recordResult(readRegister(kChargerAddress, 0x0e, &status2, 1), firstError);
    if (chargerValid) {
        sample->charger_status1 = status1;
        sample->charger_status2 = status2;
        sample->battery_present = !(status2 & 4);
        sample->external_power = (status1 & 1) != 0;
        sample->full = (status2 & 0x20) != 0;
        sample->charging = !sample->full && (status2 & 8) != 0;
        sample->valid |= T733_FG_CHARGER_STATUS;
    }

    if (!recordResult(readWord(0x10, sample->system_status), firstError)) {
        return firstError;
    }
    // The gauge must retain its programmed battery model; this driver never initializes it.
    if (!(sample->system_status & 0x1000) || sample->system_status == 0xffff) {
        return firstError ? firstError : -35;
    }
    bool auxiliaryValid = recordResult(readWord(0x22, sample->auxiliary_status), firstError);
    uint16_t raw = 0;
    if (recordResult(readSram(0x00, raw), firstError)) {
        sample->raw_soc = raw;
        if (raw <= 0x6500) {
            sample->soc_permille = (static_cast<uint32_t>(raw) * 10) >> 8;
            if (sample->soc_permille > 1000) {
                sample->soc_permille = 1000;
            }
            sample->valid |= T733_FG_SOC;
        } else {
            recordResult(-5, firstError);
        }
    }
    if (recordResult(readSram(0x03, raw), firstError)) {
        int delta = (static_cast<int>(raw & 0x7fff) * 10) / 109;
        // The power-source API accepts unsigned millivolts. An invalid
        // reading must not wrap or replace the previous measurement.
        const int voltage = 2700 + ((raw & 0x8000) ? -delta : delta);
        if (voltage > 0) {
            sample->voltage_mv = voltage;
            sample->valid |= T733_FG_VOLTAGE;
        } else {
            recordResult(-5, firstError);
        }
    }
    if (recordResult(readSram(0x05, raw), firstError) && auxiliaryValid) {
        int current = (static_cast<int>(raw & 0x7fff) * 1000) / 2044;
        if (raw & 0x8000) {
            current = -current;
        } else if (!(sample->auxiliary_status & 0x20) && chargerValid && !sample->charging) {
            current = 0;
        }
        if (sample->auxiliary_status & 0x400) {
            current = current * 25 / 10;
        }
        if (sample->system_status & 0x8000) {
            current = 0;
        }
        sample->current_ma = current;
        sample->valid |= T733_FG_CURRENT;
    }
    if (recordResult(readSram(0x07, raw), firstError)) {
        int temperature = ((static_cast<int>(raw & 0x7fff) * 10 * 2989) >> 11) >> 8;
        sample->gauge_temperature_deci_c = (raw & 0x8000) ? -temperature : temperature;
        sample->valid |= T733_FG_TEMPERATURE;
    }
    if (recordResult(readSram(0x87, raw), firstError)) {
        sample->cycle_count = raw & 0xff;
        sample->valid |= T733_FG_CYCLE;
    }
    return firstError;
}

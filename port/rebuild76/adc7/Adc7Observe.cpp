// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "NativeQcomSpmi.h"
#include "T733Adc7Info.h"
#include <IOKit/IOLib.h>
#include <pexpert/pexpert.h>
#include <string.h>

namespace {
struct Snapshot {
    uint8_t revision[2], status, sid, params[4];
};

int snapshot(Snapshot &s)
{
    // Read the conversion status before and after the selection. Neither
    // status nor the configuration reports a temperature on its own.
    uint8_t last = 0;
    int rc = native_qcom_spmi_read(0, 0x3108, &s.status, 1);
    if (!rc && (s.status & 0x82)) {
        return -16;
    }
    if (!rc) {
        rc = native_qcom_spmi_read(0, 0x3100, s.revision, sizeof(s.revision));
    }
    if (!rc) {
        rc = native_qcom_spmi_read(0, 0x3140, &s.sid, 1);
    }
    if (!rc) {
        rc = native_qcom_spmi_read(0, 0x3142, s.params, sizeof(s.params));
    }
    if (!rc) {
        rc = native_qcom_spmi_read(0, 0x3108, &last, 1);
    }
    if (!rc && last != s.status) {
        return -11;
    }
    return rc;
}

bool same(const Snapshot &a, const Snapshot &b)
{
    return a.revision[0] == b.revision[0] && a.revision[1] == b.revision[1] &&
        a.status == b.status && a.sid == b.sid &&
        a.params[0] == b.params[0] && a.params[1] == b.params[1] &&
        a.params[2] == b.params[2] && a.params[3] == b.params[3];
}

struct Pad {
    uint8_t identity[2], ctl[4], source, drive[2], enabled, latched;

    int read(uint16_t base)
    {
        int rc = native_qcom_spmi_read(1, base + 4, identity, sizeof(identity));
        if (rc) return rc;
        if (identity[0] != 0x10) return -19;
        rc = native_qcom_spmi_read(1, base + 0x40, ctl, sizeof(ctl));
        if (!rc && (identity[1] == 0x10 || identity[1] == 0x11)) {
            rc = native_qcom_spmi_read(1, base + 0x44, &source, 1);
        }
        if (!rc) rc = native_qcom_spmi_read(1, base + 0x45, drive, sizeof(drive));
        if (!rc) rc = native_qcom_spmi_read(1, base + 0x15, &enabled, 1);
        if (!rc) rc = native_qcom_spmi_read(1, base + 0x18, &latched, 1);
        return rc;
    }
};

static_assert(sizeof(Pad) == 11, "Compare only populated register bytes");

// All three T733 overlays assign GPIO2 exclusively to chg_thm_default.
// WPSS53 found an enabled digital input with a pull-down. High impedance
// disables just MASTER_EN, without changing the direction, source or pull.
constexpr uint16_t chargeBase = 0x8900;
constexpr uint8_t master = 0x80;
int chargerState(uint8_t &enable)
{
    constexpr Pad input {{0x10, 0x10}, {0, 0, 4, 0}, 0, {1, 0}, 0, 0};
    for (unsigned i = 0; i < 2; ++i) {
        NativeQcomSpmiRoute route {};
        int rc = native_qcom_spmi_route(1, 0x89, &route);
        if (rc) return rc;
        if (route.command != 131 || route.interrupt != 131 || route.ee ||
            route.writeOwner || route.irqOwner || route.registered) return -16;
        Pad pad {};
        rc = pad.read(chargeBase);
        NativeQcomSpmiIrqState state {};
        if (!rc) rc = native_qcom_spmi_irq_state(1, 0x89, &state);
        if (rc) return rc;
        if (state.access || state.pending) return -16;
        if (i && enable != pad.drive[1]) return -11;
        enable = pad.drive[1];
        pad.drive[1] &= ~master;
        if (memcmp(&pad, &input, sizeof(Pad))) return -11;
    }
    return 0;
}

bool observeSettings(unsigned pin, const NativeQcomSpmiRoute &route, int enabled)
{
    // Only the two battery pins with AP-local ownership seen on WPSS51/52.
    if (pin < 2 || pin > 3 || route.command != int(129 + pin) || route.ee ||
        route.writeOwner || route.registered || enabled < 0) return false;
    const uint16_t base = 0x8800 + (pin - 1) * 0x100;
    Pad a {}, b {};
    int rc = a.read(base);
    if (!rc) rc = b.read(base);
    if (!rc && (memcmp(&a, &b, sizeof(Pad)) || (a.drive[1] >> 7) != enabled)) rc = -11;
    if (rc) {
        printf("T733 thermal: pin=%u rc=%d\n", pin, rc);
        return false;
    }
    printf("T733 thermal: pin=%u rc=0 sub=%x mode=%x vin=%x pull=%x in=%x src=%x out=%x en=%x irq=%d owner=%u mask=%x latch=%x\n",
        pin, a.identity[1], a.ctl[0], a.ctl[1], a.ctl[2], a.ctl[3], a.source, a.drive[0],
        a.drive[1], route.interrupt, route.irqOwner, a.enabled, a.latched);
    return true;
}

// These are three separate PM7325 peripherals. GPIO4 belonged to EE2
// on WPSS50. Never issue a bus read to a pad with a foreign owner.
bool observePin(unsigned i)
{
    NativeQcomSpmiRoute pad {};
    const int route = native_qcom_spmi_route(1, 0x89 + i, &pad);
    const bool allowed = i < 2 && !route && pad.command == int(131 + i) &&
        !pad.ee && !pad.writeOwner && !pad.registered;
    int rc = 0;
    int enabled = -1;
    if (allowed) {
        const uint16_t address = 0x8946 + 0x100 * i;
        uint8_t a = 0, b = 0;
        rc = native_qcom_spmi_read(1, address, &a, 1);
        if (!rc) {
            rc = native_qcom_spmi_read(1, address, &b, 1);
        }
        if (!rc && a == b) {
            enabled = a >> 7;
        } else if (!rc) {
            rc = -11;
        }
    }
    printf("T733 adc7: pad=%u route=%d cmd=%d ee=%u owner=%u registered=%u read=%u rc=%d enabled=%d\n",
        i + 2, route, pad.command, pad.ee, pad.writeOwner, unsigned(pad.registered),
        unsigned(allowed), rc, enabled);
    return i < 2 && allowed && !rc && observeSettings(i + 2, pad, enabled);
}
} // namespace

bool t733::adc7::cellInputReady()
{
    NativeQcomSpmiRoute route {};
    if (native_qcom_spmi_route(1, 0x8a, &route) || route.command != 132 ||
        route.ee || route.writeOwner || route.registered) return false;
    // Never inspect or operate the non-local GPIO3 interrupt controller.
    constexpr Pad isolated {{0x10, 0x10}, {0, 0, 4, 0}, 0, {1, 0}, 0, 0};
    Pad pad {};
    return !pad.read(0x8a00) && !memcmp(&pad, &isolated, sizeof(pad));
}

int t733::adc7::ChargerPin::enter()
{
    uint8_t enable = 0;
    int rc = chargerState(enable);
    if (rc || enable != master) return rc ? rc : -11;
    attempted = true;
    rc = native_qcom_spmi_update8(1, chargeBase + 0x46, master, 0);
    if (!rc) rc = chargerState(enable);
    if (!rc && enable) rc = -11;
    confirmed = !rc;
    return rc;
}

int t733::adc7::ChargerPin::leave()
{
    if (!attempted) return 0;
    uint8_t enable = 0;
    int rc = chargerState(enable);
    if (rc) return rc;
    // A failed enter may have left the original value intact. A change
    // after successful entry invalidates the samples even if already back.
    if (enable == master) return confirmed ? -11 : 0;
    rc = native_qcom_spmi_update8(1, chargeBase + 0x46, master, master);
    int readback = chargerState(enable);
    if (rc || readback) return rc ? rc : readback;
    return enable == master ? 0 : -11;
}

// After the primary SPMI bus and key registrations have completed on this boot.
// Mode 1 observes, 2 samples as inherited, 3 temporarily isolates GPIO2.
// Mode 4 also lets the battery worker refresh the cell input.
extern "C" void t733_adc7_observe(void)
{
    static unsigned invoked;
    unsigned request = 0;
    if (!PE_parse_boot_argn("t733-adc-info", &request, sizeof(request)) || !request || request > 4 ||
        __atomic_exchange_n(&invoked, 1u, __ATOMIC_ACQ_REL)) {
        return;
    }
    NativeQcomSpmiRoute r {};
    int rc = native_qcom_spmi_route(0, 0x31, &r);
    printf("T733 adc7: route rc=%d cmd=%d irq=%d ee=%u owner=%u/%u registered=%u\n",
        rc, r.command, r.interrupt, r.ee, r.writeOwner, r.irqOwner, unsigned(r.registered));
    if (rc || r.command < 0 || r.interrupt < 0 || r.ee || r.writeOwner || r.irqOwner || r.registered) {
        return;
    }
    Snapshot a {}, b {};
    rc = snapshot(a);
    if (!rc) {
        rc = snapshot(b);
    }
    if (rc || !same(a, b)) {
        printf("T733 adc7: observation rc=%d status=%x/%x stable=0\n", rc, a.status, b.status);
        return;
    }
    printf("T733 adc7: observation rc=0 rev=%u.%u status=%x sid=%u dig=%x avg=%x chan=%x settle=%x stable=1\n",
        a.revision[1], a.revision[0], a.status, a.sid & 15u, a.params[0], a.params[1],
        a.params[2], a.params[3]);
    bool local = true;
    for (unsigned i = 0; i < 3; ++i) {
        const bool owned = observePin(i);
        if (i < 2 && !owned) {
            local = false;
        }
    }
    if (request >= 2) {
        // Check the controller selection before registering EOC. GPIO2
        // has a second, independent ownership and state check in mode 3.
        const bool known = local && r.command == 101 && r.interrupt == 101 &&
            !a.revision[0] && !a.revision[1] && a.status == 1 && (a.sid & 15u) == 1 &&
            a.params[0] == 0x18 && a.params[1] == 0x82 && a.params[2] == 0x44 && a.params[3] == 1;
        if (known) {
            t733_adc7_sample(a.sid, a.params, request);
        } else {
            printf("T733 adc7: sample skipped profile=0\n");
        }
    }
}

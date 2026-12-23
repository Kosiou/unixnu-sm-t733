// T733 WPSS SMP2P v1, matching the Samsung SM7325 kernel's drivers/soc/qcom/smp2p.c.
#include "Wpss.h"
namespace t733 {
static uint32_t word(const uint8_t *p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
static bool matches(const uint8_t *name, const char *s) {
    for (unsigned i = 0; i < 16; ++i) {
        if (name[i] != uint8_t(s[i])) return false;
        if (!s[i]) return true;
    }
    return false;
}
extern "C" bool t733WpssPeer(const uint8_t *item, uint32_t bytes, PeerState *out) {
    if (!item || !out || bytes < 20 + 16 * 20 || word(item) != 0x504d5324 ||
        item[4] != 1 || word(item + 8) != 13) return false; // PID 13 -> PID 0
    const uint32_t counts = word(item + 12), valid = counts >> 16;
    if ((counts & 0xffff) != 16 || valid > 16) return false;
    PeerState next = {word(item + 4) >> 8, word(item + 16), 0, 0, 0};
    for (unsigned i = 0; i < valid; ++i) {
        const uint8_t *p = item + 20 + 20 * i;
        if (matches(p, "slave-kernel")) {
            if (next.present & PeerState::HasKernel) return false;
            next.present |= PeerState::HasKernel;
            next.kernel = word(p + 16);
        } else if (matches(p, "wlan")) {
            if (next.present & PeerState::HasWlan) return false;
            next.present |= PeerState::HasWlan;
            next.wlan = word(p + 16);
        }
    }
    *out = next;
    return true;
}
} // namespace t733

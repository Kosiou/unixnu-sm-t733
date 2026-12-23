// Part of the private USB driver, paired with reserved USB and UFS allocators.
// Publish only after USB has irreversibly finished its sole stream setup.
// Never poll USB from the WLAN lifecycle and never remap the controller.
#include "WlanReservation.h"
enum { WlanClosed, WlanPublishing, WlanAvailable, WlanClaimed };
static unsigned wlan_window_state;
static bool wlan_stream_ready;
static volatile uint8_t *wlan_base;
static bool wlan_owned(void)
{
    return __atomic_load_n(&wlan_window_state, __ATOMIC_ACQUIRE) == WlanClaimed;
}
static bool wlan_publish(volatile uint8_t *mapping, unsigned physical, unsigned length,
                         unsigned slot, unsigned bank, unsigned stream, unsigned storage)
{
    if (!mapping || ((uintptr_t)mapping & 4095) || physical != 0x15000000 ||
        length != 0x100000 || slot != 6 || bank != 9 || stream != 0xe0 || storage != 3 ||
        slot == T733_WLAN_SLOT || bank == T733_WLAN_BANK) return false;
    // Only the one successful USB setup thread can call publish.
    unsigned expected = WlanClosed;
    if (!__atomic_compare_exchange_n(&wlan_window_state, &expected, WlanPublishing,
                                     false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return false;
    wlan_base = mapping;
    __atomic_store_n(&wlan_window_state, WlanAvailable, __ATOMIC_RELEASE);
    return true;
}
bool t733_wlan_take_window(struct t733_wlan_window *out)
{
    if (!out) return false;
    unsigned expected = WlanAvailable;
    if (!__atomic_compare_exchange_n(&wlan_window_state, &expected, WlanClaimed,
                                     false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return false;
    out->mapping = wlan_base;
    out->owned = wlan_owned;
    return true;
}

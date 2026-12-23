// SPDX-License-Identifier: BSD-2-Clause-Patent
// Only the board radio owner may sequence the two TLMM and GCC owners.
#pragma once
namespace t733::bluetooth {
enum class Signal : unsigned { PowerUp, Powered, Connect, Connected, Disconnect, PowerDown };
enum class PortState : unsigned { Pending, Released, Unsafe };
} // namespace t733::bluetooth
extern "C" bool t733_bt_signal(t733::bluetooth::Signal action);
extern "C" bool t733_bt_reset_low(unsigned phase);
extern "C" bool t733_bt_se7_isolated(void);
extern "C" bool t733_bt_se7_released(void);
extern "C" t733::bluetooth::PortState t733_bt_hci_version(uint64_t now);
extern "C" t733::bluetooth::PortState t733_bt_hci_poll(uint64_t now, bool stop);
extern "C" bool t733_radio_owned(void);
extern "C" bool t733_radio_requested(void);
extern "C" bool t733_wlan_runtime_open(void);

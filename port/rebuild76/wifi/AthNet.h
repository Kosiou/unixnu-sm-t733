#pragma once
#include <stdint.h>
#include <stdbool.h>
enum { T733_FRAME_MAX=1514,T733_NET_SLOTS=64 };
enum t733_address_event {
    T733_DHCP_DISCOVER, T733_DHCP_OFFER, T733_DHCP_REQUEST, T733_DHCP_ACK,
    T733_DHCP_NAK, T733_ARP_REQUEST, T733_ARP_REPLY, T733_ADDRESS_EVENTS
};
struct t733_net_stats {
    uint64_t tx,rx,dropped,errors,generation;
    uint64_t tx_failed,rx_failed;
    int tx_error,rx_error;
    // Only synchronous handoffs attempted by the pump. Do not include
    // queue rejections or asynchronous firmware completion statuses.
    uint64_t tx_down,tx_buf,tx_other,rx_down,rx_buf,rx_invalid,rx_other;
    bool offered,attached,up;
    int error;
    // Same interval for traffic, accepted and refused configuration
    // messages. Keep the last association's totals until the next link.
    uint64_t joined_tx,joined_rx,joined_tx_failed,joined_rx_failed;
    unsigned association,address[T733_ADDRESS_EVENTS];
    unsigned refused[T733_ADDRESS_EVENTS];
    // Each queue includes the slot reserved by its synchronous consumer.
    // Peak depths and disposition counts span the lifetime of the pump.
    unsigned tx_depth,rx_depth,tx_peak,rx_peak;
    uint64_t closed,invalid,full,stale;
};
struct t733_net_stats t733_net_status(void);
void t733_wifi_dump_stats(void);
// Capture the current link before copying an outbound mbuf.
bool t733_net_can_send(uint64_t *generation);
int t733_net_output(uint64_t generation,const uint8_t *bytes,unsigned long length);
// Lifecycle thread only. Attach after the initial scan and synchronous
// registry match. Drain before lx_stop(), never while holding lx_os_lock.
int t733_net_attach(void);
void t733_net_stop(void);
// Station worker only, without lx_os_lock. Wait for the current send or
// ifnet handoff before removing a vif or switching to another network.
void t733_net_quiesce(void);
// Station worker after identity checks, with lx_os_lock. Never waits for
// traffic or calls a radio/ifnet operation while holding the queue lock.
int t733_net_confirm_link(void);
int t733_if_attach(const uint8_t address[6]);
void t733_if_detach(void);
void t733_if_link(bool up);
int t733_if_input(const uint8_t *bytes,unsigned length);

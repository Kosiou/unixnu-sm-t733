#pragma once
#include "AthNet.h"
#include <sys/hakios.lx.h>
#include <string.h>

// Identify a few IPv4 configuration messages on the untagged Ethernet
// boundary. No payload, address or transaction ID leaves the queue slot.
// This is accounting only. Never filter a frame or change its disposition.
static inline unsigned address_u16(const uint8_t *bytes)
{
    return ((unsigned)bytes[0] << 8) | bytes[1];
}

static inline enum t733_address_event
t733_address_frame(const uint8_t *frame, unsigned length, bool sending)
{
    uint8_t own[6];
    if (length < 14 || length > T733_FRAME_MAX)
        return T733_ADDRESS_EVENTS;
    unsigned type = address_u16(frame + 12);
    if (type == 0x0806) {
        // Only a request from our sender address or a reply to our target
        // address. A nearby host's broadcast is not evidence of our traffic.
        const uint8_t *arp = frame + 14;
        if (length < 42 || address_u16(arp) != 1 || address_u16(arp + 2) != 0x0800 ||
            arp[4] != 6 || arp[5] != 4 || address_u16(arp + 6) != (sending ? 1u : 2u) ||
            !lx_os_radio_address(own) || memcmp(arp + (sending ? 8 : 18), own, sizeof(own)))
            return T733_ADDRESS_EVENTS;
        return sending ? T733_ARP_REQUEST : T733_ARP_REPLY;
    }
    if (type != 0x0800 || length < 14 + 20)
        return T733_ADDRESS_EVENTS;
    const uint8_t *ip = frame + 14;
    unsigned ihl = (ip[0] & 15u) * 4u;
    unsigned total = address_u16(ip + 2);
    // Ignore fragments, including the first fragment with more to follow.
    if ((ip[0] >> 4) != 4 || ip[9] != 17 || ihl < 20 || (address_u16(ip + 6) & 0xbfff) ||
        total > length - 14 || total < ihl + 8 + 240)
        return T733_ADDRESS_EVENTS;
    const uint8_t *udp = ip + ihl;
    if (address_u16(udp + 4) != total - ihl ||
        address_u16(udp) != (sending ? 68u : 67u) ||
        address_u16(udp + 2) != (sending ? 67u : 68u))
        return T733_ADDRESS_EVENTS;
    const uint8_t *dhcp = udp + 8;
    static const uint8_t cookie[] = {99, 130, 83, 99};
    if (dhcp[0] != (sending ? 1 : 2) || dhcp[1] != 1 || dhcp[2] != sizeof(own) ||
        memcmp(dhcp + 236, cookie, sizeof(cookie)) || !lx_os_radio_address(own) ||
        memcmp(dhcp + 28, own, sizeof(own)))
        return T733_ADDRESS_EVENTS;

    // Walk only the primary option area. Require an end tag and one
    // correctly sized message type. The IP length excludes Ethernet padding.
    unsigned end = total - ihl - 8;
    unsigned message = 0;
    for (unsigned i = 240; i < end;) {
        unsigned code = dhcp[i++];
        if (code == 0)
            continue;
        if (code == 255) {
            if (sending) {
                if (message == 1) return T733_DHCP_DISCOVER;
                if (message == 3) return T733_DHCP_REQUEST;
            } else {
                if (message == 2) return T733_DHCP_OFFER;
                if (message == 5) return T733_DHCP_ACK;
                if (message == 6) return T733_DHCP_NAK;
            }
            break;
        }
        if (i == end)
            break;
        unsigned n = dhcp[i++];
        if (n > end - i)
            break;
        if (code == 53) {
            if (message || n != 1 || !dhcp[i])
                break;
            message = dhcp[i];
        }
        i += n;
    }
    return T733_ADDRESS_EVENTS;
}

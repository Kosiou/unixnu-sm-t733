// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/kern_event.h>
#include <sys/kpi_mbuf.h>
#include <sys/sockio.h>
#include <sys/socket.h>
#include <net/if.h>
#include <net/if_types.h>
#include <net/if_dl.h>
#include <net/if_media.h>
#include <net/if_ether.h>
#include <net/ethernet.h>
#include <net/kpi_interface.h>
#include <net/init.h>
#include <net/bpf.h>
#include <netinet/in.h>
#include <sys/hakios.lx.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
// Adapted from this device's NativeUsbNetwork BSD KPI implementation.
#include "AthNet.h"
#include "AthApple.h"
#include "AthRegistry.h"
#include "AthDiagnostics.h"
#include "AthController.h"
#include "AthStation.h"
static ifnet_t network_interface;
static uint8_t device_mac[ETHER_ADDR_LEN];
static const uint8_t broadcast_mac[ETHER_ADDR_LEN]={255,255,255,255,255,255};
static unsigned interface_ready;

// Never take the driver's queue lock from a protocol callback. DLIL
// invokes add/del while holding the exclusive interface lock.
static struct {
    unsigned inet,inet6,setflags,setaddr,media,on,off,output_failed;
    unsigned config_media,config_early,config_active;
    int protocol_error,event_error,output_error;
} bsd;
#define IF_COUNT(k) ((void)__atomic_fetch_add(&bsd.k,1u,__ATOMIC_RELAXED))
#define IF_READ(k) __atomic_load_n(&bsd.k,__ATOMIC_RELAXED)
#define IF_WRITE(k,v) __atomic_store_n(&bsd.k,(v),__ATOMIC_RELAXED)

static void protocol_result(protocol_family_t family,unsigned present,errno_t error)
{
    if (error) IF_WRITE(protocol_error,error);
    else if (family == AF_INET) IF_WRITE(inet,present);
    else if (family == AF_INET6) IF_WRITE(inet6,present);
}

static errno_t network_add_proto(ifnet_t interface,protocol_family_t family,
                                 const struct ifnet_demux_desc *list,uint32_t count)
{
    errno_t error = ether_add_proto(interface,family,list,count);
    protocol_result(family,1,error);
    return error;
}

static errno_t network_del_proto(ifnet_t interface,protocol_family_t family)
{
    errno_t error = ether_del_proto(interface,family);
    protocol_result(family,0,error);
    return error;
}

struct interface_sample {
    unsigned flags;
    errno_t if_error,address_error;
    bool checked,assigned,linklocal;
};

// No station or queue lock across a BSD lookup. The list holds references
// to its entries, and the named interface must still be our own en0.
static struct interface_sample interface_status(bool check_ip)
{
    struct interface_sample sample = {0};
    ifnet_t interface = NULL;
    ifaddr_t *list = NULL;
    errno_t error;
    sample.if_error = ifnet_find_by_name("en0", &interface);
    if (sample.if_error) return sample;
    if (!__atomic_load_n(&interface_ready, __ATOMIC_ACQUIRE) ||
        __atomic_load_n(&network_interface, __ATOMIC_ACQUIRE) != interface ||
        ifnet_subfamily(interface) != IFNET_SUBFAMILY_WIFI) {
        sample.if_error = ENXIO;
        goto out;
    }
    sample.flags = ifnet_flags(interface);
    if (!check_ip) goto out;
    sample.checked = true;
    error = ifnet_get_address_list_family(interface, &list, AF_INET);
    // On this XNU an empty family returns ENXIO and no list.
    if (error || !list) {
        sample.address_error = error == ENXIO ? 0 : error ? error : EIO;
        goto out;
    }
    for (unsigned i = 0; list[i]; ++i) {
        struct sockaddr_in addr = {0};
        error = ifaddr_address(list[i], (struct sockaddr *)&addr, sizeof(addr));
        if (error || addr.sin_family != AF_INET || addr.sin_len != sizeof(addr)) {
            sample.address_error = error ? error : EPROTO;
            break;
        }
        uint32_t ip = ntohl(addr.sin_addr.s_addr);
        if (IN_LINKLOCAL(ip)) sample.linklocal = true;
        else if ((ip >> 24) && (ip >> 24) < 224 && !IN_LOOPBACK(ip)) sample.assigned = true;
    }
out:
    if (list) ifnet_free_address_list(list);
    ifnet_release(interface);
    return sample;
}

void t733_wifi_dump_stats(void)
{
    const struct t733_apple_stats a = t733_apple_stats();
    struct t733_scan_info s;
    struct t733_join_info j;
    // Confirmation takes the station lock before the queue lock. The pump
    // releases the queue lock before calling the radio or BSD. Follow that
    // order on both sides of the potentially sleeping interface query.
    lx_os_lock();
    t733_station_snapshot_locked(&s, &j);
    const uint64_t sequence = j.sequence;
    const uint64_t scan = s.generation;
    uint64_t generation;
    const bool up = t733_net_can_send(&generation);
    const bool check = up && j.joined && s.attached && s.powered && !s.busy && !t733_driver_ending();
    const bool attached = s.attached;
    lx_os_unlock();
    struct interface_sample sample = {0};
    if (attached) sample = interface_status(check);
    lx_os_lock();
    t733_station_snapshot_locked(&s, &j);
    const struct t733_net_stats end = t733_net_status();
    const bool changed = scan != s.generation || sequence != j.sequence ||
        generation != end.generation || attached != s.attached ||
        (check && (!j.joined || s.busy || !s.powered || t733_driver_ending()));
    lx_os_unlock();
    const unsigned flags = sample.flags;
    const bool valid_address = sample.checked && !changed && !sample.address_error && end.up;
    const struct t733_registry_stats r = t733_registry_status();
    const struct t733_ath_counters d = t733_ath_diagnostics();
    printf("T733 WIFI api get=%u set=%u denied=%u scan=%u result=%u join=%u unsupported=%u last=%u cfgcaps=%u cfgreads=%u\n",
           a.gets, a.sets, a.denied, a.scans, a.results, a.joins, a.unsupported,
           a.last_unsupported, a.config_binds, a.config_reads);
    printf("T733 WIFI selection attempts=%u stage=%u error=%d leaves=%u lastset=%u matched=%u eligible=%u restricted=%u\n",
           a.attempts, a.selection_stage, a.selection_error, a.leaves, a.last_unsupported_set,
           a.matched, a.eligible, a.restricted);
#define RADIO_COUNT(name) ((unsigned)d.count[T733_ATH_##name])
    printf("T733 WIFI radio channel=%u failed=%u auth=%u denied=%u timeout=%u assoc=%u refused=%u expired=%u ready=%u lost=%u\n",
           RADIO_COUNT(CHANNEL), RADIO_COUNT(CHANNEL_FAILED), RADIO_COUNT(AUTH_OK),
           RADIO_COUNT(AUTH_REFUSED), RADIO_COUNT(AUTH_TIMEOUT), RADIO_COUNT(ASSOC_OK),
           RADIO_COUNT(ASSOC_REFUSED), RADIO_COUNT(ASSOC_TIMEOUT), RADIO_COUNT(AUTHORIZED),
           RADIO_COUNT(DISCONNECT));
#undef RADIO_COUNT
    printf("T733 WIFI feedback missed=%llu expired=%llu acked=%llu unconfirmed=%llu noack=%llu freed=%llu\n",
           d.count[T733_ATH_BEACON_MISS],d.count[T733_ATH_BEACON_TIMEOUT],
           d.count[T733_ATH_TX_ACKED],d.count[T733_ATH_TX_UNCONFIRMED],
           d.count[T733_ATH_TX_NO_ACK],d.count[T733_ATH_TX_FREED]);
    printf("T733 WIFI scan phase=%u power=%u busy=%u channels=%u stations=%u rejected=%u overflow=%u error=%d\n",
           (unsigned)t733_driver_status().phase, s.powered, s.busy, s.channels, s.count, s.rejected, s.overflow, s.error);
    printf("T733 WIFI registry stack=%u queries=%u interfaces=%u controllers=%u manager=%u denied=%u failed=%u\n",
           r.stack,r.queries,r.interfaces,r.controllers,r.manager,a.config_denied,a.config_failed);
    printf("T733 WIFI bsd up=%u running=%u inet=%u inet6=%u setflags=%u setaddr=%u media=%u on=%u off=%u protoerr=%d eventerr=%d\n",
           !!(flags & IFF_UP),!!(flags & IFF_RUNNING),IF_READ(inet),IF_READ(inet6),IF_READ(setflags),
           IF_READ(setaddr),IF_READ(media),IF_READ(on),IF_READ(off),IF_READ(protocol_error),IF_READ(event_error));
    printf("T733 WIFI failures output=%u outerr=%d transmit=%llu txerr=%d input=%llu rxerr=%d\n",
           IF_READ(output_failed),IF_READ(output_error),end.tx_failed,end.tx_error,end.rx_failed,end.rx_error);
    printf("T733 WIFI reason txdown=%llu txbuf=%llu txother=%llu rxdown=%llu rxbuf=%llu rxinvalid=%llu rxother=%llu\n",
           end.tx_down,end.tx_buf,end.tx_other,end.rx_down,end.rx_buf,end.rx_invalid,end.rx_other);
    printf("T733 WIFI config media=%u early=%u active=%u failedget=%u error=%d cfgrole=%u mgrrole=%u\n",
           IF_READ(config_media),IF_READ(config_early),IF_READ(config_active),
           a.config_failed_get,a.config_error,r.config_roles,r.manager_roles);
    printf("T733 WIFI dispatch step=%u unjoined=%u scanning=%u get383=%u set383=%u getother=%u setother=%u lastget=%u lastset=%u\n",
           a.config_step,a.config_idle,a.config_busy,a.get_property,a.set_property,
           a.other_get,a.other_set,a.last_other_get,a.last_other_set);
    printf("T733 WIFI channels ok=%u failed=%u error=%d count=%u low=%u passive=%u get51=%u set51=%u query=%u command=%u\n",
           a.channels_ok,a.channels_failed,a.channels_error,a.channels_count,a.channels_low,
           a.channels_passive,a.get_locale,a.set_locale,a.last_query,a.last_command);
    printf("T733 WIFI control connected=%u busy=%u off=%u failed=%u scanerr=%d leave=%u leaveerr=%d on=%u down=%u powerfail=%u powererr=%d\n",
           a.scan_connected,a.scan_busy,a.scan_off,a.scan_failed,a.scan_error,a.leave_failed,
           a.leave_error,a.power_on,a.power_off,a.power_failed,a.power_error);
    printf("T733 WIFI notices scan=%u join=%u link=%u power=%u posted=%u failed=%u error=%d plans=%u\n",
           a.scan_events,a.join_events,a.link_events,a.power_events,a.post_ok,a.post_failed,
           a.post_error,s.plan_reads_during_scan);
    printf("T733 WIFI probe seq=%llu gen=%llu changed=%u leaving=%u iferr=%d checked=%u addrerr=%d local=%u\n",
           j.sequence,end.generation,changed,j.leaving,sample.if_error,sample.checked,
           sample.address_error,valid_address && sample.linklocal);
    printf("T733 WIFI traffic tx=%llu rx=%llu txfailed=%llu rxfailed=%llu\n",
           end.joined_tx,end.joined_rx,end.joined_tx_failed,end.joined_rx_failed);
    printf("T733 WIFI address association=%u discover=%u offer=%u request=%u ack=%u nak=%u arpout=%u arpin=%u\n",
           end.association,end.address[T733_DHCP_DISCOVER],end.address[T733_DHCP_OFFER],
           end.address[T733_DHCP_REQUEST],end.address[T733_DHCP_ACK],end.address[T733_DHCP_NAK],
           end.address[T733_ARP_REQUEST],end.address[T733_ARP_REPLY]);
    printf("T733 WIFI refused discover=%u offer=%u request=%u ack=%u nak=%u arpout=%u arpin=%u\n",
           end.refused[T733_DHCP_DISCOVER],end.refused[T733_DHCP_OFFER],
           end.refused[T733_DHCP_REQUEST],end.refused[T733_DHCP_ACK],end.refused[T733_DHCP_NAK],
           end.refused[T733_ARP_REQUEST],end.refused[T733_ARP_REPLY]);
    printf("T733 WIFI queue txdepth=%u rxdepth=%u txpeak=%u rxpeak=%u closed=%llu invalid=%llu full=%llu stale=%llu\n",
           end.tx_depth,end.rx_depth,end.tx_peak,end.rx_peak,end.closed,end.invalid,end.full,end.stale);
    printf("T733 WIFI link joined=%u joining=%u error=%d carrier=%u ipv4=%u tx=%llu rx=%llu dropped=%llu errors=%llu\n",
           j.joined, j.joining, j.error, end.up, valid_address && sample.assigned,
           end.tx, end.rx, end.dropped, end.errors);
}
static errno_t network_output(ifnet_t interface, mbuf_t packets)
{
    errno_t first_error = 0;
    while (packets) {
        mbuf_t packet = packets;
        packets = mbuf_nextpkt(packet);
        mbuf_setnextpkt(packet, NULL);
        size_t length = mbuf_pkthdr_len(packet);
        unsigned char bytes[T733_FRAME_MAX];
        uint64_t generation;
        errno_t error = 0;
        if (!__atomic_load_n(&interface_ready, __ATOMIC_ACQUIRE)
            || !t733_net_can_send(&generation)
            || !(ifnet_flags(interface) & IFF_UP)) {
            error = ENETDOWN;
        } else if (length < ETHER_HDR_LEN || length > sizeof(bytes)) {
            error = EMSGSIZE;
        } else {
            error = mbuf_copydata(packet, 0, length, bytes);
            if (!error) {
                error = t733_net_output(generation, bytes, length);
            }
        }
        if (!error) {
            bpf_tap_out(interface, DLT_EN10MB, packet, NULL, 0);
            ifnet_stat_increment_out(interface, 1, (uint32_t)length, 0);
        } else {
            IF_COUNT(output_failed);
            IF_WRITE(output_error,error);
            ifnet_stat_increment_out(interface, 0, 0, 1);
            if (!first_error) {
                first_error = error;
            }
        }
        mbuf_freem(packet);
    }
    return first_error;
}

static errno_t network_ioctl(ifnet_t interface, u_long command, void *data)
{
    struct ifreq *request = data;
    switch (command) {
    case T733_WIFI_GET:case T733_WIFI_SET:
        return t733_apple_ioctl(command,data);
    case SIOCSIFADDR:
        IF_COUNT(setaddr);
        return ifnet_set_flags(interface, IFF_UP | IFF_RUNNING, IFF_UP | IFF_RUNNING);
    case SIOCSIFFLAGS:
        IF_COUNT(setflags);
        return ifnet_set_flags(interface, (ifnet_flags(interface) & IFF_UP)
            ? IFF_RUNNING : 0, IFF_RUNNING);
    case SIOCSIFMTU:
        if (request->ifr_mtu < 576 || request->ifr_mtu > ETHERMTU) {
            return EINVAL;
        }
        return ifnet_set_mtu(interface, (uint32_t)request->ifr_mtu);
    case SIOCGIFDEVMTU:
        request->ifr_devmtu.ifdm_current = (int)ifnet_mtu(interface);
        request->ifr_devmtu.ifdm_min = 576;
        request->ifr_devmtu.ifdm_max = ETHERMTU;
        return 0;
    case SIOCADDMULTI:
    case SIOCDELMULTI:
        return 0;
    case SIOCGIFMEDIA32:
    case SIOCGIFMEDIA64: {
        unsigned published = t733_registry_publication_started();
        IF_COUNT(media);
        struct ifmediareq *media = data;
        user_addr_t list = command == SIOCGIFMEDIA64
            ? ((struct ifmediareq64 *)data)->ifmu_ulist
            : CAST_USER_ADDR_T(((struct ifmediareq32 *)data)->ifmu_ulist);
        int available = IFM_IEEE80211 | IFM_AUTO;
        int count = media->ifm_count;
        media->ifm_current = available;
        media->ifm_active = available;
        media->ifm_mask = 0;
        media->ifm_status = IFM_AVALID
            | (t733_net_can_send(NULL) ? IFM_ACTIVE : 0);
        if (t733_apple_client() == T733_WIFI_CONFIG) {
            IF_COUNT(config_media);
            if (!published) IF_COUNT(config_early);
            if (media->ifm_status & IFM_ACTIVE) IF_COUNT(config_active);
        }
        media->ifm_count = 1;
        if (list && count > 0) {
            return copyout(&available, list, sizeof(available));
        }
        return 0;
    }
    case SIOCSIFMEDIA:
        return request->ifr_media == (IFM_IEEE80211 | IFM_AUTO) ? 0 : EINVAL;
    default:
        return EOPNOTSUPP;
    }
}

static void network_detached(ifnet_t interface)
{
    (void)interface;
    __atomic_store_n(&interface_ready, 0u, __ATOMIC_RELEASE);
}

void t733_if_link(bool up)
{
    ifnet_t interface = __atomic_load_n(&network_interface, __ATOMIC_ACQUIRE);
    if (!interface || !__atomic_load_n(&interface_ready, __ATOMIC_ACQUIRE)) return;
    struct LinkEventData {
        uint32_t family;
        uint32_t unit;
        char name[IFNAMSIZ];
    };
    // XNU can declare event_data as a flexible array or a single word.
    // ifnet_event always starts its copy at KEV_MSG_HEADER_SIZE.
    _Alignas(struct kern_event_msg) char message[KEV_MSG_HEADER_SIZE
        + sizeof(struct LinkEventData)] = { 0 };
    struct kern_event_msg *header = (struct kern_event_msg *)message;
    struct LinkEventData *event = (struct LinkEventData *)(message + KEV_MSG_HEADER_SIZE);
    header->total_size = sizeof(message);
    header->vendor_code = KEV_VENDOR_APPLE;
    header->kev_class = KEV_NETWORK_CLASS;
    header->kev_subclass = KEV_DL_SUBCLASS;
    header->event_code = up ? KEV_DL_LINK_ON : KEV_DL_LINK_OFF;
    event->family = ifnet_family(interface);
    event->unit = (uint32_t)ifnet_unit(interface);
    strlcpy(event->name, ifnet_name(interface), sizeof(event->name));
    errno_t error = ifnet_event(interface, header);
    if (error) IF_WRITE(event_error,error);
    else if (up) IF_COUNT(on);
    else IF_COUNT(off);
}

int t733_if_attach(const uint8_t mac[6])
{
    if (!mac || __atomic_load_n(&network_interface, __ATOMIC_ACQUIRE)) return EINVAL;
    memcpy(device_mac, mac, sizeof(device_mac));
    struct ifnet_init_eparams parameters = { 0 };
    parameters.ver = IFNET_INIT_CURRENT_VERSION;
    parameters.len = sizeof(parameters);
    parameters.flags = IFNET_INIT_LEGACY | IFNET_INIT_NX_NOAUTO;
    parameters.uniqueid = device_mac;
    parameters.uniqueid_len = sizeof(device_mac);
    parameters.name = "en";
    parameters.subfamily = IFNET_SUBFAMILY_WIFI;
    parameters.unit = 0;
    parameters.family = IFNET_FAMILY_ETHERNET;
    parameters.type = IFT_ETHER;
    parameters.output = network_output;
    parameters.demux = ether_demux;
    parameters.add_proto = network_add_proto;
    parameters.del_proto = network_del_proto;
    parameters.check_multi = ether_check_multi;
    parameters.framer_extended = ether_frameout_extended;
    parameters.ioctl = network_ioctl;
    parameters.detach = network_detached;
    parameters.broadcast_addr = broadcast_mac;
    parameters.broadcast_len = sizeof(broadcast_mac);
    ifnet_t interface = NULL;
    errno_t error = ifnet_allocate_extended(&parameters, &interface);
    if (error) {
        return error;
    }
    ifnet_set_addrlen(interface, ETHER_ADDR_LEN);
    ifnet_set_hdrlen(interface, ETHER_HDR_LEN);
    ifnet_set_mtu(interface, ETHERMTU);
    ifnet_set_flags(interface, IFF_BROADCAST | IFF_MULTICAST | IFF_SIMPLEX, 0xffff);
    ifnet_set_offload(interface, 0);
    struct sockaddr_dl address = { 0 };
    address.sdl_len = sizeof(address);
    address.sdl_family = AF_LINK;
    address.sdl_type = IFT_ETHER;
    address.sdl_alen = ETHER_ADDR_LEN;
    memcpy(LLADDR(&address), device_mac, sizeof(device_mac));
    error = ifnet_attach(interface, &address);
    if (error) {
        ifnet_release(interface);
        return error;
    }
    __atomic_store_n(&network_interface, interface, __ATOMIC_RELEASE);
    t733_station_listen(t733_apple_event);
    bpfattach(interface, DLT_EN10MB, ETHER_HDR_LEN);
    __atomic_store_n(&interface_ready, 1u, __ATOMIC_RELEASE);
    return 0;
}

void t733_if_detach(void)
{
    ifnet_t interface = __atomic_load_n(&network_interface, __ATOMIC_ACQUIRE);
    if (!interface) return;
    __atomic_store_n(&interface_ready, 0u, __ATOMIC_RELEASE);
    t733_station_listen(NULL);
    __atomic_store_n(&network_interface, NULL, __ATOMIC_RELEASE);
    ifnet_detach(interface);
    ifnet_release(interface);
}

int t733_if_input(const uint8_t *bytes, unsigned length)
{
    ifnet_t interface = __atomic_load_n(&network_interface, __ATOMIC_ACQUIRE);
    if (!interface || !__atomic_load_n(&interface_ready, __ATOMIC_ACQUIRE)
        || !(ifnet_flags(interface) & IFF_UP)) return ENETDOWN;
    if (!bytes || length < ETHER_HDR_LEN || length > T733_FRAME_MAX) return EMSGSIZE;
    mbuf_t packet = NULL;
    unsigned chunks = 1;
    errno_t error = mbuf_allocpacket(MBUF_DONTWAIT, length, &chunks, &packet);
    if (error) {
        return error;
    }
    error = mbuf_copyback(packet, 0, length, bytes, MBUF_DONTWAIT);
    if (error) {
        mbuf_freem(packet);
        return error;
    }
    void *header = mbuf_data(packet);
    mbuf_pkthdr_setrcvif(packet, interface);
    mbuf_pkthdr_setheader(packet, header);
    mbuf_pkthdr_setlen(packet, length - ETHER_HDR_LEN);
    error = mbuf_setdata(packet, (char *)header + ETHER_HDR_LEN, length - ETHER_HDR_LEN);
    if (error) {
        mbuf_freem(packet);
        return error;
    }
    bpf_tap_in(interface, DLT_EN10MB, packet, header, ETHER_HDR_LEN);
    struct ifnet_stat_increment_param stats = { 0 };
    stats.packets_in = 1;
    stats.bytes_in = length;
    // ifnet_input consumes the mbuf on both success and failure.
    return ifnet_input(interface, packet, &stats);
}

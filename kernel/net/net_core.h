/* KallistiOS ##version##

   kernel/net/net_core.h
   Copyright (C) 2026 Paul Cercueil

*/

#ifndef __LOCAL_NET_CORE_H
#define __LOCAL_NET_CORE_H

#include <kos/cdefs.h>

__BEGIN_DECLS

#include <errno.h>
#include <kos/workqueue.h>
#include <kos/net.h>
#include <netinet/in.h>

/* Default-interface host membership. IPv4 groups use mapped addresses. */
#define NET_GROUP_LIMIT 32
static inline bool net_is_group(const struct in6_addr *addr) {
    return IN6_IS_ADDR_MULTICAST(addr) ||
           (IN6_IS_ADDR_V4MAPPED(addr) && (addr->s6_addr[12] & 0xf0) == 0xe0);
}
int net_group_change(const struct in6_addr *addr, bool join);
void net_group_input(const uint8_t *data, size_t size, bool v6);

/* Protocol dispatch result for an unclaimed unicast datagram. */
#define NET_PORT_UNREACHABLE (-3)

struct net_feedback {
    struct in6_addr local, remote;
    uint16_t sport, dport;
    uint32_t seq, mtu;
    int error, protocol;
};

void net_tcp_feedback(const struct net_feedback *msg);
void net_udp_feedback(const struct net_feedback *msg);
void net_icmp_feedback(const uint8_t *data, size_t size, const struct in6_addr *target, bool v6);

/* One retained frame per unresolved neighbor, charged across both families. */
struct net_pending {
    size_t size;
    uint8_t packet[];
};

struct net_pending *net_pending_copy(const void *hdr, size_t len,
                                     const uint8_t *data, int size);
void net_pending_free(struct net_pending *pending);

extern netif_t net_loop_if;
int net_loop_send(const void *header, size_t len, const uint8_t *data, size_t size);
void net_loop_shutdown(void);

static inline bool net_loop_destination(const struct in6_addr *addr) {
    return IN6_IS_ADDR_LOOPBACK(addr) ||
           (IN6_IS_ADDR_V4MAPPED(addr) && addr->s6_addr[12] == 127);
}

void __poll_socket_event(uintptr_t key, short event);

extern workqueue_t *net_wq;

/* Keep a temporary lack of TX space distinct from a failed interface. */
static inline int net_tx_frame(netif_t *net, const uint8_t *frame, int size, int blocking) {
    int rc = net->if_tx(net, frame, size, blocking);
    if(rc >= 0)
        return 0;
    errno = rc == NETIF_TX_AGAIN ? EAGAIN : ENETDOWN;
    return -1;
}

/* Private lookup result. Preserve the solicitation's errno on failure. */
#define NET_SOLICIT_FAILED (-4)
int net_arp_lookup_mode(netif_t *net, const uint8_t ip[4], uint8_t mac[6],
                        const ip_hdr_t *pkt, const uint8_t *data, int size, int blocking);
int net_ndp_lookup_mode(netif_t *net, const struct in6_addr *ip, uint8_t mac[6],
                        const ipv6_hdr_t *pkt, const uint8_t *data, int size, int blocking);
int net_icmp6_send_nsol_mode(netif_t *net, const struct in6_addr *dst,
                             const struct in6_addr *target, int dupdet, int blocking);

__END_DECLS

#endif /* !__LOCAL_NET_CORE_H */

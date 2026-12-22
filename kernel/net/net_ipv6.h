/* KallistiOS ##version##

   kernel/net/net_ipv6.h
   Copyright (C) 2010, 2012, 2013 Lawrence Sebald

*/

#ifndef __LOCAL_NET_IPV6_H
#define __LOCAL_NET_IPV6_H

#include <stdbool.h>
#include <kos/net.h>

#include "net_ipv4.h"

typedef struct ipv6_ext_hdr_s {
    uint8_t       next_header;
    uint8_t       ext_length;
    uint8_t       data[];
} __packed ipv6_ext_hdr_t;

typedef struct ipv6_pseudo_hdr_s {
    struct in6_addr src_addr;
    struct in6_addr dst_addr;
    uint32_t          upper_layer_len;
    uint8_t           zero[3];
    uint8_t           next_header;
} __packed ipv6_pseudo_hdr_t;

#define IPV6_HDR_EXT_HOP_BY_HOP     0
#define IPV6_HDR_EXT_ROUTING        43
#define IPV6_HDR_EXT_FRAGMENT       44
#define IPV6_HDR_ENCAP_SEC_PAYLOAD  50
#define IPV6_HDR_AUTHENTICATION     51
#define IPV6_HDR_ICMP               58
#define IPV6_HDR_NONE               59
#define IPV6_HDR_EXT_DESTINATION    60

typedef struct {
    uint8_t protocol, reserved;
    uint16_t offset;
    uint32_t id;
} __packed ipv6_frag_hdr_t;

/* Skip locally consumable extension headers. Stop at a fragment or transport. */
int net_ipv6_walk(uint8_t *next, const uint8_t *payload, size_t size, bool reassembled);
int net_ipv6_dispatch(netif_t *src, const uint8_t *pkt, size_t size, bool reassembled);
int net_ipv6_reassemble(netif_t *net, const ipv6_hdr_t *ip,
                        const uint8_t *data, size_t size);
int net_ipv6_send_packet(netif_t *net, ipv6_hdr_t *hdr, const uint8_t *data,
                         size_t data_size);
int net_ipv6_send(netif_t *net, const uint8_t *data, size_t data_size,
                  int hop_limit, int tos, int proto, const struct in6_addr *src,
                  const struct in6_addr *dst);
int net_ipv6_input(netif_t *src, const uint8_t *pkt, size_t pktsize,
                   const eth_hdr_t *eth);
uint16_t net_ipv6_checksum_pseudo(const struct in6_addr *src,
                                const struct in6_addr *dst,
                                uint32_t upper_len, uint8_t next_hdr);

extern const struct in6_addr in6addr_linklocal_allnodes;
extern const struct in6_addr in6addr_linklocal_allrouters;

/* Init and Shutdown */
int net_ipv6_init(void);
void net_ipv6_shutdown(void);

int net_ipv6_send_mode(netif_t *net, const uint8_t *data, size_t data_size,
                       int hop_limit, int tos, int proto, const struct in6_addr *src,
                       const struct in6_addr *dst, int blocking);

int net_ipv6_send_packet_mode(netif_t *net, ipv6_hdr_t *hdr, const uint8_t *data,
                              size_t data_size, int blocking);

#endif /* !__LOCAL_NET_IPV6_H */

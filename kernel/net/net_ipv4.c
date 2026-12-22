/* KallistiOS ##version##

   kernel/net/net_ipv4.c

   Copyright (C) 2005, 2006, 2007, 2008, 2009, 2010, 2012, 2013,
                 2016 Lawrence Sebald

   Copyright (C) 2026 Falco Girgis

   Portions adapted from KOS' old net_icmp.c file:
   Copyright (C) 2002 Megan Potter

*/

#include <stdalign.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <arpa/inet.h>
#include <kos/net.h>
#include <kos/fs_socket.h>
#include <kos/timer.h>

#include "net_core.h"
#include "net_ipv4.h"
#include "net_icmp.h"

static net_ipv4_stats_t ipv4_stats = { 0 };

/* Determine if a given IP is in the current network */
static int __pure is_in_network(const uint8_t src[4], const uint8_t dest[4],
                         const uint8_t netmask[4]) {
    int i;

    for(i = 0; i < 4; i++) {
        if((dest[i] & netmask[i]) != (src[i] & netmask[i]))
            return 0;
    }

    return 1;
}

/* Determine if a given IP is the adapter's broadcast address. */
static int __pure is_broadcast(const uint8_t dest[4], const uint8_t bc[4]) {
    int i;

    for(i = 0; i < 4; ++i) {
        if(dest[i] != bc[i])
            return 0;
    }

    return 1;
}

/* Send a packet on the specified network adapter */
int net_ipv4_send_packet(netif_t *net, ip_hdr_t *hdr, const uint8_t *data,
                         size_t size) {
    return net_ipv4_send_packet_mode(net, hdr, data, size, NETIF_BLOCK);
}

int net_ipv4_send_packet_mode(netif_t *net, ip_hdr_t *hdr, const uint8_t *data,
                              size_t size, int blocking) {
    if((ntohl(hdr->dest) >> 24) == 127) {
        int rv = net_loop_send(hdr, (hdr->version_ihl & 15) * 4, data, size);
        if(!rv)
            ++ipv4_stats.pkt_sent;
        return rv;
    }
    uint8_t dest_ip[4];
    uint8_t dest_mac[6];
    eth_hdr_t *ehdr;
    int err;

    if(net == NULL) {
        net = net_default_dev;

        if(!net) {
            errno = ENETDOWN;
            return -1;
        }
    }

    if(net == &net_loop_if) {
        errno = ENETUNREACH;
        return -1;
    }
    net_ipv4_parse_address(ntohl(hdr->dest), dest_ip);

    bool eth = !(net->flags & NETIF_NOETH);
    size_t ihl = (hdr->version_ihl & 15) * 4;

    /* Are we sending a broadcast packet? */
    if(eth && (hdr->dest == 0xFFFFFFFF || is_broadcast(dest_ip, net->broadcast))) {
        /* Set the destination to the datalink layer broadcast address. */
        memset(dest_mac, 0xFF, 6);
    }
    else if(eth && (dest_ip[0] & 0xf0) == 0xe0) {
        const uint8_t mac[6] = {1, 0, 0x5e, dest_ip[1] & 0x7f, dest_ip[2], dest_ip[3]};
        memcpy(dest_mac, mac, 6);
    }
    else if(eth) {
        /* Is it in our network? */
        if(!is_in_network(net->ip_addr, dest_ip, net->netmask)) {
            memcpy(dest_ip, net->gateway, 4);
        }

        /* Get our destination's MAC address. If we do not have the MAC address
           cached, return a distinguished error to the upper-level protocol so
           that it can decide what to do. */
        err = net_arp_lookup_mode(net, dest_ip, dest_mac, hdr, data, size, blocking);

        if(err < 0 && err != -2) {
            if(err != NET_SOLICIT_FAILED)
                errno = err == -3 ? ENOBUFS : (blocking ? ENETUNREACH : EAGAIN);
            ++ipv4_stats.pkt_send_failed;
            return -1;
        }
        else if(err == -2) {
            /* It'll send when the ARP reply comes in (assuming one does), so
               return success. */
            return 0;
        }
    }

    /* Resolve before splitting so ARP can queue the whole datagram. */
    if(net->mtu <= (int)ihl || size > UINT16_MAX - ihl) {
        errno = EMSGSIZE;
        return -1;
    }
    if(size + ihl > (size_t)net->mtu)
        return net_ipv4_frag_send(net, hdr, data, size, blocking);

    size_t link = eth ? sizeof(eth_hdr_t) : 0;
    alignas(32) uint8_t pkt[link + ihl + size];
    if(eth) {
        ehdr = (eth_hdr_t *)pkt;
        memcpy(ehdr->dest, dest_mac, 6);
        memcpy(ehdr->src, net->mac_addr, 6);
        ehdr->type[0] = 0x08;
        ehdr->type[1] = 0x00;
    }
    memcpy(pkt + link, hdr, ihl);
    if(size)
        memcpy(pkt + link + ihl, data, size);
    if(net_tx_frame(net, pkt, sizeof(pkt), blocking) < 0) {
        ++ipv4_stats.pkt_send_failed;
        return -1;
    }
    ++ipv4_stats.pkt_sent;
    return 0;
}

int net_ipv4_send(netif_t *net, const uint8_t *data, size_t size, int id, int ttl,
                  int tos, int proto, uint32_t src, uint32_t dst) {
    return net_ipv4_send_mode(net, data, size, id, ttl, tos, proto, src, dst, NETIF_BLOCK);
}

int net_ipv4_send_mode(netif_t *net, const uint8_t *data, size_t size, int id, int ttl,
                       int tos, int proto, uint32_t src, uint32_t dst, int blocking) {
    ip_hdr_t hdr;

    if(size > UINT16_MAX - sizeof(hdr)) {
        errno = EMSGSIZE;
        return -1;
    }
    if((ntohl(dst) >> 24) == 127)
        net = &net_loop_if;
    else if(net == &net_loop_if || (!net && !net_default_dev)) {
        errno = ENETDOWN;
        return -1;
    }

    /* If the ID is -1, generate a random ID value that can be used in case the
       packet gets fragmented. */
    if(id == -1) {
        id = rand() & 0xFFFF;
    }

    /* Fill in the IPv4 Header */
    hdr.version_ihl = 0x45;
    hdr.tos = tos;
    hdr.length = htons(size + 20);
    hdr.packet_id = id;
    hdr.flags_frag_offs = proto == IPPROTO_TCP ? htons(0x4000) : 0;
    hdr.ttl = ttl;
    hdr.protocol = proto;
    hdr.checksum = 0;
    hdr.src = src;
    hdr.dest = dst;

    hdr.checksum = net_ipv4_checksum((uint8_t *)&hdr, sizeof(ip_hdr_t), 0);

    return net_ipv4_send_packet_mode(net, &hdr, data, size, blocking);
}

int net_ipv4_send_inplace(netif_t *net, uint8_t *frame, size_t size, int id,
                          int ttl, int tos, int proto, uint32_t src, uint32_t dst) {
    eth_hdr_t *ehdr = (eth_hdr_t *)frame;
    ip_hdr_t *hdr = (ip_hdr_t *)(frame + sizeof(eth_hdr_t));
    uint8_t *data = frame + NET_IPV4_FRAME_HDR_SIZE;
    uint8_t dest_ip[4];
    uint8_t dest_mac[6];
    int err;

    if((ntohl(dst) >> 24) == 127)
        net = &net_loop_if;
    if(!net) {
        net = net_default_dev;

        if(!net) {
            errno = ENETDOWN;
            return -1;
        }
    }

    /* If the ID is -1, generate a random ID value that can be used in case the
       packet gets fragmented. */
    if(id == -1)
        id = rand() & 0xFFFF;

    /* Match net_ipv6_send()'s handling of an unset hop limit. */
    if(ttl <= 0)
        ttl = net->hop_limit ? net->hop_limit : 255;

    /* Build the IPv4 header in place, directly in front of the segment. */
    hdr->version_ihl = 0x45;
    hdr->tos = tos;
    hdr->length = htons(size + sizeof(ip_hdr_t));
    hdr->packet_id = id;
    hdr->flags_frag_offs = proto == IPPROTO_TCP ? htons(0x4000) : 0;
    hdr->ttl = ttl;
    hdr->protocol = proto;
    hdr->checksum = 0;
    hdr->src = src;
    hdr->dest = dst;
    hdr->checksum = net_ipv4_checksum((uint8_t *)hdr, sizeof(ip_hdr_t), 0);

    net_ipv4_parse_address(ntohl(dst), dest_ip);

    /* Only handle a single unfragmented frame on an ethernet link. Loopback,
       header-less links (e.g. PPP), and anything that would need fragmentation
       needs to go through the copy-based path */
    if((net->flags & NETIF_NOETH) || dest_ip[0] == 0x7F ||
       (size + sizeof(ip_hdr_t)) > (size_t)net->mtu)
        return net_ipv4_send_packet(net, hdr, data, size);

    /* Are we sending a broadcast packet? */
    if(dst == 0xFFFFFFFF || is_broadcast(dest_ip, net->broadcast)) {
        memset(dest_mac, 0xFF, 6);
    }
    else {
        /* Is it in our network? */
        if(!is_in_network(net->ip_addr, dest_ip, net->netmask))
            memcpy(dest_ip, net->gateway, 4);

        /* Get our destination's MAC address. If we do not have the MAC address
           cached, return a distinguished error to the upper-level protocol so
           that it can decide what to do. */
        err = net_arp_lookup(net, dest_ip, dest_mac, hdr, data, size);

        if(err < 0 && err != -2) {
            errno = err == -3 ? ENOBUFS : ENETUNREACH;
            ++ipv4_stats.pkt_send_failed;
            return -1;
        }
        else if(err == -2) {
            /* It'll send when the ARP reply comes in (assuming one does), so
               return success. */
            return 0;
        }
    }

    /* Put the IP header / data into our ethernet packet */
    memcpy(ehdr->dest, dest_mac, 6);
    memcpy(ehdr->src, net->mac_addr, 6);
    ehdr->type[0] = 0x08;
    ehdr->type[1] = 0x00;

    if(net->if_tx(net, frame, NET_IPV4_FRAME_HDR_SIZE + size, NETIF_BLOCK) < 0) {
        ++ipv4_stats.pkt_send_failed;
        errno = ENETDOWN;
        return -1;
    }
    ++ipv4_stats.pkt_sent;

    return 0;
}

int net_ipv4_input(netif_t *src, const uint8_t *pkt, size_t pktsize,
                   const eth_hdr_t *eth) {
    const ip_hdr_t *ip;
    const uint8_t *data;
    size_t hdrlen;
    uint8_t ipa[4];

    if(pktsize < sizeof(ip_hdr_t)) {
        /* This is obviously a bad packet, drop it */
        ++ipv4_stats.pkt_recv_bad_size;
        return -1;
    }

    ip = (const ip_hdr_t *)pkt;
    hdrlen = (ip->version_ihl & 0x0F) << 2;

    if((ip->version_ihl >> 4) != 4 || hdrlen < sizeof(*ip) ||
       ntohs(ip->length) < hdrlen || ntohs(ip->length) > pktsize) {
        /* The packet is smaller than the listed header length, bail */
        ++ipv4_stats.pkt_recv_bad_size;
        return -1;
    }

    /* Check ip header checksum */
    if(net_ipv4_checksum((uint8_t *)ip, hdrlen, 0)) {
        /* The checksums don't match, bail */
        ++ipv4_stats.pkt_recv_bad_chksum;
        return -1;
    }

    data = (const uint8_t *)(pkt + hdrlen);

    /* Add the sender to the ARP cache, if they're not already there. */
    if(eth) {
        net_ipv4_parse_address(ntohl(ip->src), ipa);
        net_arp_insert(src, eth->src, ipa, timer_ms_gettime64());
    }

    /* Submit the packet for possible reassembly. */
    return net_ipv4_reassemble(src, ip, data, ntohs(ip->length) - hdrlen);
}

int net_ipv4_input_proto(netif_t *src, const ip_hdr_t *ip, const uint8_t *data) {
    size_t hdrlen = (ip->version_ihl & 0x0F) << 2;
    size_t datalen = ntohs(ip->length) - hdrlen;
    int rv;

    /* Send the packet along to the appropriate protocol. */
    switch(ip->protocol) {
        case 2: /* IGMP */
            if(ip->ttl == 1 && datalen >= 8 && !net_ipv4_checksum(data, datalen, 0))
                net_group_input(data, datalen, false);
            return 0;
        case IPPROTO_ICMP:
            ++ipv4_stats.pkt_recv;
            return net_icmp_input(src, ip, data, datalen);

        default:
            rv = fs_socket_input(src, AF_INET, ip->protocol, ip, data, datalen);

            if(rv == NET_PORT_UNREACHABLE) {
                if(ip->dest == INADDR_BROADCAST || (ntohl(ip->dest) >> 28) == 14 ||
                   !memcmp(&ip->dest, src->broadcast, 4))
                    return 0;
                return net_icmp_send_dest_unreach(src, 3, (const uint8_t *)ip);
            }
            if(rv > -2) {
                ++ipv4_stats.pkt_recv;
                return rv;
            }
    }

    /* There's no handler for this packet type, send an ICMP Destination
       Unreachable, and log the unknown protocol. */
    ++ipv4_stats.pkt_recv_bad_proto;
    net_icmp_send_dest_unreach(src, ICMP_PROTOCOL_UNREACHABLE, (uint8_t *)ip);

    return -1;
}

uint32_t __pure net_ipv4_address(const uint8_t addr[4]) {
    return (addr[0] << 24) | (addr[1] << 16) | (addr[2] << 8) | (addr[3]);
}

void net_ipv4_parse_address(uint32_t addr, uint8_t out[4]) {
    out[0] = (uint8_t)((addr >> 24) & 0xFF);
    out[1] = (uint8_t)((addr >> 16) & 0xFF);
    out[2] = (uint8_t)((addr >> 8) & 0xFF);
    out[3] = (uint8_t)(addr & 0xFF);
}

uint16_t __pure net_ipv4_checksum_pseudo(in_addr_t src, in_addr_t dst, uint8_t proto,
                                uint16_t len) {
    ipv4_pseudo_hdr_t ps = { src, dst, 0, proto, htons(len) };

    return ~net_ipv4_checksum((uint8_t *)&ps, sizeof(ipv4_pseudo_hdr_t), 0);
}

net_ipv4_stats_t net_ipv4_get_stats(void) {
    return ipv4_stats;
}

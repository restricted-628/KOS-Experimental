/* KallistiOS ##version##

   kernel/net/net_ipv6.c
   Copyright (C) 2010, 2012, 2013 Lawrence Sebald

*/

#include <stdalign.h>
#include <stdint.h>
#include <string.h>
#include <netinet/in.h>
#include <kos/net.h>
#include <kos/irq.h>
#include <arpa/inet.h>
#include <kos/fs_socket.h>
#include <errno.h>

#include "net_ipv6.h"
#include "net_icmp6.h"
#include "net_core.h"
#include "net_ipv4.h"

#if __GNUC__ >= 9
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Waddress-of-packed-member"
#endif

static net_ipv6_stats_t ipv6_stats = { 0 };
const struct in6_addr in6addr_any = IN6ADDR_ANY_INIT;
const struct in6_addr in6addr_loopback = IN6ADDR_LOOPBACK_INIT;

/* These few aren't in the IEEE 1003.1-2008 spec, but do appear on (at least)
   Mac OS X (in not strictly compliant mode) and are useful for us... */
const struct in6_addr in6addr_linklocal_allnodes = {
    {   {
            0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01
        }
    }
};
const struct in6_addr in6addr_linklocal_allrouters = {
    {   {
            0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02
        }
    }
};

static int __pure is_in_network(netif_t *net, const struct in6_addr *ip) {
    int i;

    /* Make sure its not trivially link-local */
    if(IN6_IS_ADDR_LINKLOCAL(ip)) {
        return 1;
    }

    /* Go through each prefix, and see if any match */
    for(i = 0; i < net->ip6_addr_count; ++i) {
        if(!memcmp(ip, &net->ip6_addrs[i], 8)) {
            return 1;
        }
    }

    return 0;
}

/* Send a packet on the specified network adapter */
int net_ipv6_send_packet(netif_t *net, ipv6_hdr_t *hdr, const uint8_t *data,
                         size_t data_size) {
    return net_ipv6_send_packet_mode(net, hdr, data, data_size, NETIF_BLOCK);
}

int net_ipv6_send_packet_mode(netif_t *net, ipv6_hdr_t *hdr, const uint8_t *data,
                              size_t data_size, int blocking) {
    struct in6_addr dst = hdr->dst_addr;
    if(IN6_IS_ADDR_LOOPBACK(&dst)) {
        int rv = net_loop_send(hdr, sizeof(*hdr), data, data_size);
        if(!rv)
            ++ipv6_stats.pkt_sent;
        return rv;
    }
    uint8_t dst_mac[6];
    int err;
    eth_hdr_t *ehdr;

    if(!net) {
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
    unsigned mtu = net->mtu > 0 ? (unsigned)net->mtu : 1500;
    if(net->mtu6 && net->mtu6 < mtu)
        mtu = net->mtu6;
    bool eth = !(net->flags & NETIF_NOETH);
    if(eth && IN6_IS_ADDR_MULTICAST(&dst)) {
        dst_mac[0] = dst_mac[1] = 0x33;
        dst_mac[2] = hdr->dst_addr.__s6_addr.__s6_addr8[12];
        dst_mac[3] = hdr->dst_addr.__s6_addr.__s6_addr8[13];
        dst_mac[4] = hdr->dst_addr.__s6_addr.__s6_addr8[14];
        dst_mac[5] = hdr->dst_addr.__s6_addr.__s6_addr8[15];
    }
    else if(eth) {
        if(!is_in_network(net, &dst)) {
            dst = net->ip6_gateway;
        }

        err = net_ndp_lookup_mode(net, &dst, dst_mac, hdr, data, data_size, blocking);

        if(err < 0 && err != -2) {
            if(err != NET_SOLICIT_FAILED)
                errno = err == -3 ? ENOBUFS : (blocking ? ENETUNREACH : EAGAIN);
            ++ipv6_stats.pkt_send_failed;
            return -1;
        }
        else if(err == -2) {
            return 0;
        }
    }

    /* Resolve the next hop once, before fragmenting. NDP can retain one
       complete pending packet per neighbor. */
    if(data_size > UINT16_MAX || mtu < sizeof(*hdr) + sizeof(ipv6_frag_hdr_t) + 8) {
        ++ipv6_stats.pkt_send_failed;
        errno = EMSGSIZE;
        return -1;
    }
    size_t link = eth ? sizeof(eth_hdr_t) : 0;
    size_t capacity = mtu - sizeof(*hdr);
    bool split = data_size > capacity;
    size_t chunk = split ? (capacity - sizeof(ipv6_frag_hdr_t)) & ~(size_t)7 : data_size;
    alignas(32) uint8_t pkt[link + (split ? mtu : sizeof(*hdr) + data_size)];
    if(eth) {
        ehdr = (eth_hdr_t *)pkt;
        memcpy(ehdr->dest, dst_mac, 6);
        memcpy(ehdr->src, net->mac_addr, 6);
        ehdr->type[0] = 0x86;
        ehdr->type[1] = 0xDD;
    }
    memcpy(pkt + link, hdr, sizeof(*hdr));
    ipv6_hdr_t *ip = (ipv6_hdr_t *)(pkt + link);
    ipv6_frag_hdr_t *frag = (ipv6_frag_hdr_t *)(pkt + link + sizeof(*ip));
    if(split) {
        static uint32_t ident;
        irq_disable_scoped();
        ip->next_header = IPV6_HDR_EXT_FRAGMENT;
        frag->protocol = hdr->next_header;
        frag->reserved = 0;
        frag->id = htonl(++ident);
    }
    size_t offset = 0;
    do {
        size_t length = data_size - offset;
        size_t head = link + sizeof(*ip);
        if(length > chunk)
            length = chunk;
        if(split) {
            frag->offset = htons(offset | (offset + length < data_size));
            ip->length = htons(sizeof(*frag) + length);
            head += sizeof(*frag);
        }
        if(length)
            memcpy(pkt + head, data + offset, length);
        if(net_tx_frame(net, pkt, head + length, blocking) < 0) {
            ++ipv6_stats.pkt_send_failed;
            return -1;
        }
        ++ipv6_stats.pkt_sent;
        offset += length;
    } while(offset < data_size);
    return 0;
}

int net_ipv6_send(netif_t *net, const uint8_t *data, size_t data_size,
                  int hop_limit, int tos, int proto, const struct in6_addr *src,
                  const struct in6_addr *dst) {
    return net_ipv6_send_mode(net, data, data_size, hop_limit, tos, proto, src, dst, NETIF_BLOCK);
}

int net_ipv6_send_mode(netif_t *net, const uint8_t *data, size_t data_size,
                       int hop_limit, int tos, int proto, const struct in6_addr *src,
                       const struct in6_addr *dst, int blocking) {
    ipv6_hdr_t hdr;

    if(data_size > UINT16_MAX) {
        errno = EMSGSIZE;
        return -1;
    }
    if(net_loop_destination(dst))
        net = &net_loop_if;
    else if(net == &net_loop_if) {
        errno = ENETUNREACH;
        return -1;
    }

    if(!net) {
        net = net_default_dev;

        if(!net) {
            errno = ENETDOWN;
            return -1;
        }
    }

    /* Set up the hop limit. We need to do this here, in case we end up passing
       this off to the IPv4 code, otherwise we could end up with a 0 down there
       for the ttl, which would be bad. */
    if(!hop_limit) {
        if(net->hop_limit)
            hop_limit = net->hop_limit;
        else
            hop_limit = 255;
    }

    /* If this is actually going both to and from an IPv4 address, use the IPv4
       send function to do the rest. Note that only V4-mapped addresses are
       supported here (::ffff:x.y.z.w) */
    if(IN6_IS_ADDR_V4MAPPED(src) && IN6_IS_ADDR_V4MAPPED(dst)) {
        return net_ipv4_send_mode(net, data, data_size, -1, hop_limit, tos, proto,
                             src->__s6_addr.__s6_addr32[3],
                             dst->__s6_addr.__s6_addr32[3], blocking);
    }
    else if(IN6_IS_ADDR_V4MAPPED(src) || IN6_IS_ADDR_V4MAPPED(dst) ||
            IN6_IS_ADDR_V4COMPAT(src) || IN6_IS_ADDR_V4COMPAT(dst)) {
        return -1;
    }

    hdr.version_lclass = 0x60 | ((tos >> 4) & 0x0F);  /* version 6 + TC high nibble */
    hdr.hclass_lflow = (tos & 0x0F) << 4;  /* TC low nibble (flow label = 0) */
    hdr.lclass = 0;
    hdr.length = htons(data_size);
    hdr.next_header = proto;
    hdr.hop_limit = hop_limit;
    hdr.src_addr = *src;
    hdr.dst_addr = *dst;

    return net_ipv6_send_packet_mode(net, &hdr, data, data_size, blocking);
}

int net_ipv6_input(netif_t *src, const uint8_t *pkt, size_t pktsize,
                   const eth_hdr_t *eth) {
    ipv6_hdr_t *ip;
    size_t len;

    if(pktsize < sizeof(ipv6_hdr_t)) {
        /* This is obviously a bad packet, drop it */
        ++ipv6_stats.pkt_recv_bad_size;
        return -1;
    }

    ip = (ipv6_hdr_t *)pkt;
    len = ntohs(ip->length);

    if((ip->version_lclass >> 4) != 6 || pktsize < len + sizeof(ipv6_hdr_t)) {
        /* The packet is of size less than the payload length + the size of a
           minimal IPv6 header; it must be bad, drop it */
        ++ipv6_stats.pkt_recv_bad_size;
        return -1;
    }

    if(eth)
        net_ndp_insert(src, eth->src, &ip->src_addr, 1);
    return net_ipv6_dispatch(src, pkt, sizeof(*ip) + len, false);
}

/* RFC 8200 host processing. A fragment can carry destination options,
   but it cannot restart the hop-by-hop chain or re-enter reassembly. */
int net_ipv6_walk(uint8_t *next, const uint8_t *data, size_t size, bool reassembled) {
    size_t off = 0;
    bool routed = false, dest = false;
    for(;;) {
        if(*next == IPV6_HDR_EXT_FRAGMENT)
            return reassembled ? -1 : (int)off;
        if(*next != IPV6_HDR_EXT_HOP_BY_HOP && *next != IPV6_HDR_EXT_ROUTING &&
           *next != IPV6_HDR_EXT_DESTINATION)
            return (int)off;
        if(size - off < 8)
            return -1;
        const uint8_t *p = data + off;
        size_t len = (p[1] + 1u) * 8;
        if(len > size - off)
            return -1;
        if(*next == IPV6_HDR_EXT_ROUTING) {
            /* This host does not forward source routes. */
            if(reassembled || routed || p[3])
                return -1;
            routed = true;
            dest = false;
        }
        else {
            if(*next == IPV6_HDR_EXT_HOP_BY_HOP) {
                if(off || reassembled)
                    return -1;
            }
            else {
                if(dest)
                    return -1;
                dest = true;
            }
            for(size_t i = 2; i < len; ) {
                unsigned type = p[i++];
                if(!type)
                    continue;
                if(i == len || p[i] > len - i - 1 || (type & 0xc0))
                    return -1;
                i += 1u + p[i];
            }
        }
        *next = p[0];
        off += len;
    }
}

int net_ipv6_dispatch(netif_t *src, const uint8_t *pkt, size_t pktsize, bool reassembled) {
    const ipv6_hdr_t *ip = (const ipv6_hdr_t *)pkt;
    const uint8_t *data = pkt + sizeof(*ip);
    size_t len = pktsize - sizeof(*ip);
    uint8_t next_hdr = ip->next_header;
    int off = net_ipv6_walk(&next_hdr, data, len, reassembled);
    if(off < 0) {
        ++ipv6_stats.pkt_recv_bad_proto;
        return -1;
    }
    ipv6_hdr_t normalized;
    if(off) {
        data += off;
        len -= off;
        normalized = *ip;
        normalized.next_header = next_hdr;
        normalized.length = htons(len);
        ip = &normalized;
    }
    int rv;
    switch(next_hdr) {
        case IPV6_HDR_NONE:
            return 0;
        case IPV6_HDR_EXT_FRAGMENT:
            return net_ipv6_reassemble(src, ip, data, len);

        case IPV6_HDR_ICMP:
            if(!off)
                normalized = *ip;
            return net_icmp6_input(src, &normalized, data, len);

        default:
            rv = fs_socket_input(src, AF_INET6, next_hdr, ip, data, len);
            if(rv == NET_PORT_UNREACHABLE)
                return net_icmp6_send_dest_unreach(src, 4, pkt, pktsize);

            if(rv == -2) {
                /* We don't know what to do with this packet, so send an ICMPv6
                   message indicating that. */
                ++ipv6_stats.pkt_recv_bad_proto;
                if(off)
                    return -1;
                return net_icmp6_send_param_prob(src,
                                                 ICMP6_PARAM_PROB_UNK_HEADER, 6,
                                                 pkt, pktsize);
            }

            ++ipv6_stats.pkt_recv;
            return rv;
    }

    return 0;
}

net_ipv6_stats_t net_ipv6_get_stats(void) {
    return ipv6_stats;
}

uint16_t net_ipv6_checksum_pseudo(const struct in6_addr *src,
                                const struct in6_addr *dst,
                                uint32_t upper_len, uint8_t next_hdr) {
    ipv6_pseudo_hdr_t ps;

    /* Since the src and dst addresses aren't necessarily aligned when we send
       them in from header processing, do this the hard way. */
    memcpy(&ps.src_addr, src, sizeof(struct in6_addr));
    memcpy(&ps.dst_addr, dst, sizeof(struct in6_addr));

    /* If this is actually an IPv4 packet, do the calculation there instead. */
    if(IN6_IS_ADDR_V4MAPPED(&ps.src_addr) &&
            IN6_IS_ADDR_V4MAPPED(&ps.dst_addr)) {
        return net_ipv4_checksum_pseudo(ps.src_addr.__s6_addr.__s6_addr32[3],
                                        ps.dst_addr.__s6_addr.__s6_addr32[3],
                                        next_hdr, (uint16_t)upper_len);
    }

    ps.upper_layer_len = htonl(upper_len);
    ps.next_header = next_hdr;
    ps.zero[0] = ps.zero[1] = ps.zero[2] = 0;

    return ~net_ipv4_checksum((uint8_t *)&ps, sizeof(ipv6_pseudo_hdr_t), 0);
}

int net_ipv6_init(void) {
    if(!net_default_dev || (net_default_dev->flags & NETIF_NOETH))
        return 0;

    /* Make sure we're registered to get "All nodes" multicasts from the
       ethernet layer. */
    uint8_t mac[6] = { 0x33, 0x33, 0x00, 0x00, 0x00, 0x01 };
    net_multicast_add(mac);

    /* Also register for the one for our link-local address' solicited nodes
       group (which will do the same for all our other addresses too). */
    mac[2] = 0xFF;
    mac[3] = net_default_dev->ip6_lladdr.s6_addr[13];
    mac[4] = net_default_dev->ip6_lladdr.s6_addr[14];
    mac[5] = net_default_dev->ip6_lladdr.s6_addr[15];
    net_multicast_add(mac);

    return 0;
}

void net_ipv6_shutdown(void) {
    if(!net_default_dev || (net_default_dev->flags & NETIF_NOETH))
        return;

    uint8_t mac[6] = { 0x33, 0x33, 0x00, 0x00, 0x00, 0x01 };

    /* Remove from the all nodes multicast group */
    net_multicast_del(mac);

    /* ... and our solicited nodes multicast group */
    mac[2] = 0xFF;
    mac[3] = net_default_dev->ip6_lladdr.s6_addr[13];
    mac[4] = net_default_dev->ip6_lladdr.s6_addr[14];
    mac[5] = net_default_dev->ip6_lladdr.s6_addr[15];
    net_multicast_del(mac);
}

#if __GNUC__ >= 9
#pragma GCC diagnostic pop
#endif

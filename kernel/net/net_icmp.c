/* KallistiOS ##version##

   kernel/net/net_icmp.c

   Copyright (C) 2002 Megan Potter
   Copyright (C) 2005, 2006, 2007, 2009, 2010, 2011, 2013 Lawrence Sebald

 */

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>

#include <sys/queue.h>
#include <kos/dbglog.h>
#include <kos/net.h>
#include <kos/thread.h>
#include <kos/timer.h>
#include <arpa/inet.h>

#include <errno.h>
#include "net_core.h"
#include "net_ipv6.h"
#include "net_icmp.h"
#include "net_ipv4.h"

/*
This file implements RFC 792, the Internet Control Message Protocol.
Currently implemented message types are:
   0  - Echo Reply
   3  - Destination Unreachable
   8  - Echo
   11 - Time Exceeded

Message types that are not implemented yet (if ever):
   4  - Source Quench
   5  - Redirect
   6  - Alternate Host Address
   9  - Router Advertisement
   10 - Router Solicitation
   12 - Parameter Problem
   14 - Timestamp Reply
   13 - Timestamp
   15 - Information Request
   16 - Information Reply
   17 - Address Mask Request
   18 - Address Mask Reply
   30 - Traceroute
   31 - Datagram Conversion Error
   32 - Mobile Host Redirect
   33 - Where-Are-You
   34 - Here-I-Am
   35 - Mobile Registration Request
   36 - Mobile Registration Reply
   37 - Domain Name Request
   38 - Domain Name Reply
   Any other numbers not listed in the earlier list...
*/

static void icmp_default_echo_cb(const uint8_t *ip, uint16_t seq, uint64_t delta_us,
                                 uint8_t ttl, const uint8_t* data, size_t data_sz) {
    (void)data;

    if(delta_us != (uint64_t) - 1) {
        printf("%zu bytes from %d.%d.%d.%d: icmp_seq=%d ttl=%d time=%.3f ms\n",
               data_sz, ip[0], ip[1], ip[2], ip[3], seq, ttl,
               delta_us / 1000.0);
    }
    else {
        printf("%zu bytes from %d.%d.%d.%d: icmp_seq=%d ttl=%d\n", data_sz,
               ip[0], ip[1], ip[2], ip[3], seq, ttl);
    }
}

/* The default echo (ping) callback */
net_echo_cb net_icmp_echo_cb = icmp_default_echo_cb;

/* Handle Echo Reply (ICMP type 0) packets */
static void net_icmp_input_0(netif_t *src, const ip_hdr_t *ip, icmp_hdr_t *icmp,
                             const uint8_t *d, size_t s) {
    uint64_t tmr, otmr;
    uint16_t seq;

    (void)src;
    (void)icmp;

    tmr = timer_us_gettime64();
    seq = (d[7] | (d[6] << 8));

    /* Read back the time if we have it */
    if(s >= sizeof(icmp_hdr_t) + 8) {
        otmr = ((uint64_t)d[8] << 56) | ((uint64_t)d[9] << 48) |
               ((uint64_t)d[10] << 40) | ((uint64_t)d[11] << 32) |
               (d[12] << 24) | (d[13] << 16) | (d[14] << 8) | (d[15]);
        net_icmp_echo_cb((uint8_t *)&ip->src, seq, tmr - otmr, ip->ttl, d, s);
    }
    else {
        net_icmp_echo_cb((uint8_t *)&ip->src, seq, -1, ip->ttl, d, s);
    }
}

/* Handle Echo (ICMP type 8) packets */
static void net_icmp_input_8(netif_t *src, const ip_hdr_t *ip, icmp_hdr_t *icmp,
                             const uint8_t *d, size_t s) {
    /* Set type to echo reply */
    icmp->type = ICMP_MESSAGE_ECHO_REPLY;

    /* Recompute the ICMP header checksum */
    icmp->checksum = 0;
    icmp->checksum = net_ipv4_checksum((uint8_t *)icmp, ntohs(ip->length) -
                                       4 * (ip->version_ihl & 0x0f), 0);

    /* Set the destination to the original source, and substitute in our IP
       for the src (done this way so that pings that are broadcasted get an
       appropriate reply), and send it away. */
    net_ipv4_send(src, d, s, ip->packet_id, 255, 0, 1, ip->dest, ip->src);
}

/* Router errors contain only a prefix of the original datagram. Match
   the quoted endpoints and transport identity before notifying a socket. */
void net_icmp_feedback(const uint8_t *data, size_t size, const struct in6_addr *target, bool v6) {
    struct net_feedback msg = {0};
    if(size < 8)
        return;
    unsigned type = data[0], code = data[1];
    const uint8_t *q = data + 8;
    size -= 8;
    unsigned length, headers;
    if(v6) {
        if(size < 40 || q[0] >> 4 != 6)
            return;
        memcpy(&msg.local, q + 8, 16);
        memcpy(&msg.remote, q + 24, 16);
        if(IN6_IS_ADDR_V4MAPPED(&msg.local) || IN6_IS_ADDR_V4MAPPED(&msg.remote))
            return;
        uint8_t next = q[6];
        int off = net_ipv6_walk(&next, q + 40, size - 40, false);
        if(off < 0)
            return;
        headers = 40 + off;
        if(next == IPV6_HDR_EXT_FRAGMENT) {
            if(size - headers < 8 || q[headers + 2] || (q[headers + 3] & 0xf8))
                return;
            next = q[headers];
            headers += 8;
            off = net_ipv6_walk(&next, q + headers, size - headers, true);
            if(off < 0)
                return;
            headers += off;
        }
        msg.protocol = next;
        length = 40 + ((q[4] << 8) | q[5]);
    }
    else {
        if(size < 20 || q[0] >> 4 != 4 || (q[6] & 31) || q[7])
            return;
        headers = (q[0] & 15) * 4;
        if(headers < 20 || headers > size || net_ipv4_checksum(q, headers, 0))
            return;
        msg.local.s6_addr[10] = msg.local.s6_addr[11] = 255;
        msg.remote = msg.local;
        memcpy(&msg.local.s6_addr[12], q + 12, 4);
        memcpy(&msg.remote.s6_addr[12], q + 16, 4);
        msg.protocol = q[9];
        length = (q[2] << 8) | q[3];
    }
    if(size < headers + 8 || length < headers + 8 || memcmp(&msg.local, target, 16))
        return;
    memcpy(&msg.sport, q + headers, 2);
    memcpy(&msg.dport, q + headers + 2, 2);
    memcpy(&msg.seq, q + headers + 4, 4);
    msg.seq = ntohl(msg.seq);
    if(v6 ? type == 2 : (type == 3 && code == 4)) {
        uint32_t mtu;
        memcpy(&mtu, data + 4, 4);
        mtu = ntohl(mtu);
        if(!v6)
            mtu &= 0xffff;
        if(!mtu || mtu >= length || (v6 && code))
            return;
        unsigned minimum = v6 ? 1280 : 68;
        msg.mtu = mtu < minimum ? minimum : mtu;
        msg.error = EMSGSIZE;
    }
    else if(v6 ? type == 3 : type == 11)
        msg.error = ETIMEDOUT;
    else if(v6 ? type == 1 : type == 3)
        msg.error = code == (v6 ? 4 : 3) ? ECONNREFUSED :
                    code == 0 ? ENETUNREACH : EHOSTUNREACH;
    else
        return;
    if(msg.protocol == IPPROTO_TCP)
        net_tcp_feedback(&msg);
    else if(msg.protocol == IPPROTO_UDP || msg.protocol == IPPROTO_UDPLITE)
        net_udp_feedback(&msg);
}

int net_icmp_input(netif_t *src, const ip_hdr_t *ip, const uint8_t *d, size_t s) {
    icmp_hdr_t *icmp;
    int i;

    if(s < 8)
        return -1;
    /* Find ICMP header */
    icmp = (icmp_hdr_t*)d;

    /* Check the ICMP checksum */
    i = net_ipv4_checksum(d, s, 0);

    if(i) {
        dbglog(DBG_KDEBUG, "net_icmp: icmp with invalid checksum\n");
        return -1;
    }

    switch(icmp->type) {
        case ICMP_MESSAGE_ECHO_REPLY:
            net_icmp_input_0(src, ip, icmp, d, s);
            break;

        case ICMP_MESSAGE_DEST_UNREACHABLE:
        case ICMP_MESSAGE_TIME_EXCEEDED: {
            struct in6_addr target = IN6ADDR_ANY_INIT;
            target.s6_addr[10] = target.s6_addr[11] = 255;
            memcpy(&target.s6_addr[12], &ip->dest, 4);
            net_icmp_feedback(d, s, &target, false);
            break;
        }

        case ICMP_MESSAGE_ECHO:
            net_icmp_input_8(src, ip, icmp, d, s);
            break;

        default:
            dbglog(DBG_KDEBUG, "net_icmp: unknown icmp type: %d\n",
                   icmp->type);
    }

    return 0;
}

/* Send an ICMP Echo (PING) packet to the specified device */
int net_icmp_send_echo(netif_t *net, const uint8_t ipaddr[4], uint16_t ident,
                       uint16_t seq, const uint8_t *data, size_t size) {
    icmp_hdr_t *icmp;
    int r = -1;
    uint16_t sz = sizeof(icmp_hdr_t) + size + 8;
    uint8_t databuf[sz];
    uint32_t src;
    uint64_t t;

    icmp = (icmp_hdr_t *)databuf;

    /* Fill in the ICMP Header */
    icmp->type = ICMP_MESSAGE_ECHO;
    icmp->code = 0;
    icmp->checksum = 0;
    icmp->misc.m16[0] = htons(ident);
    icmp->misc.m16[1] = htons(seq);
    memcpy(databuf + sizeof(icmp_hdr_t) + 8, data, size);

    /* Put the time in now, at the latest possible time (since we have to
       calculate the checksum over it) */
    t = timer_us_gettime64();
    databuf[sizeof(icmp_hdr_t) + 0] = t >> 56;
    databuf[sizeof(icmp_hdr_t) + 1] = t >> 48;
    databuf[sizeof(icmp_hdr_t) + 2] = t >> 40;
    databuf[sizeof(icmp_hdr_t) + 3] = t >> 32;
    databuf[sizeof(icmp_hdr_t) + 4] = t >> 24;
    databuf[sizeof(icmp_hdr_t) + 5] = t >> 16;
    databuf[sizeof(icmp_hdr_t) + 6] = t >>  8;
    databuf[sizeof(icmp_hdr_t) + 7] = t >>  0;

    /* Compute the ICMP Checksum */
    icmp->checksum = net_ipv4_checksum(databuf, sz, 0);

    /* If we're sending to the loopback, set that as our source too. */
    if(ipaddr[0] == 127) {
        src = net_ipv4_address(ipaddr);
    }
    else {
        src = net_ipv4_address(net->ip_addr);
    }

    r = net_ipv4_send(net, databuf, sz, seq, 255, 0, 1, htonl(src),
                      htonl(net_ipv4_address(ipaddr)));

    return r;
}

/* Send an ICMP Destination Unreachable packet in reply to the given message */
int net_icmp_send_dest_unreach(netif_t *net, uint8_t code, const uint8_t *msg) {
    icmp_hdr_t *icmp;
    const ip_hdr_t *orig_msg = (ip_hdr_t *)msg;
    int hdrsz = (orig_msg->version_ihl & 0x0F) << 2;
    int sz = hdrsz + 8 > ntohs(orig_msg->length) ? ntohs(orig_msg->length) : hdrsz + 8;
    uint8_t databuf[sizeof(icmp_hdr_t) + sz];

    icmp = (icmp_hdr_t *)databuf;

    /* Fill in the ICMP Header */
    icmp->type = ICMP_MESSAGE_DEST_UNREACHABLE;
    icmp->code = code;
    icmp->checksum = 0;
    icmp->misc.m32 = 0;
    memcpy(databuf + sizeof(icmp_hdr_t), orig_msg, sz);

    /* Compute the ICMP Checksum */
    icmp->checksum = net_ipv4_checksum(databuf, sizeof(icmp_hdr_t) + sz, 0);

    /* Send the packet away */
    return net_ipv4_send(net, databuf, sizeof(icmp_hdr_t) + sz, 0, 255, 0, 1,
                         orig_msg->dest, orig_msg->src);
}

/* Send an ICMP Time Exceeded packet in reply to the given message */
int net_icmp_send_time_exceeded(netif_t *net, uint8_t code, const uint8_t *msg) {
    icmp_hdr_t *icmp;
    const ip_hdr_t *orig_msg = (ip_hdr_t *)msg;
    int hdrsz = (orig_msg->version_ihl & 0x0F) << 2;
    int sz = hdrsz + 8 > ntohs(orig_msg->length) ? ntohs(orig_msg->length) : hdrsz + 8;
    uint8_t databuf[sizeof(icmp_hdr_t) + sz];

    icmp = (icmp_hdr_t *)databuf;

    /* Fill in the ICMP Header */
    icmp->type = ICMP_MESSAGE_TIME_EXCEEDED;
    icmp->code = code;
    icmp->checksum = 0;
    icmp->misc.m32 = 0;
    memcpy(databuf + sizeof(icmp_hdr_t), orig_msg, sz);

    /* Compute the ICMP Checksum */
    icmp->checksum = net_ipv4_checksum(databuf, sizeof(icmp_hdr_t) + sz, 0);

    /* Send the packet away */
    return net_ipv4_send(net, databuf, sizeof(icmp_hdr_t) + sz, 0, 255, 0, 1,
                         orig_msg->dest, orig_msg->src);
}

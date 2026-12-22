/* KallistiOS ##version##

   kernel/net/net_ipv4_frag.c
   Copyright (C) 2009, 2013 Lawrence Sebald

*/

#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <arpa/inet.h>

#include <kos/net.h>
#include <kos/mutex.h>
#include <kos/timer.h>

#include "net_core.h"
#include "net_ipv4.h"
#include "net_ipv6.h"

/* NetBSD 11 ip_reass.c admission and completion rules adapted for
   contiguous KOS packets. See NETBSD-LICENSES. */
enum { FRAG_LIMIT = 8, FRAG_BYTES = 128 * 1024, MAX_HEADER = 60 };
static size_t reserved;
static unsigned active;

#define IP_FRAG_POLL_PERIOD_MS 2000

struct ip_frag {
    TAILQ_ENTRY(ip_frag) listhnd;

    struct in6_addr src, dst;
    uint32_t ident;
    uint8_t proto;
    bool v6;
    netif_t *iface;
    unsigned header_len;
    uint8_t *data;
    uint8_t bitfield[1024]; /* one bit per eight payload bytes */
    int cur_length;
    int total_length;
    uint64_t death_time;
};

TAILQ_HEAD(ip_frag_list, ip_frag);

static struct ip_frag_list frags;
static mutex_t frag_mutex = MUTEX_INITIALIZER;
static int initted = 0;

static void frag_remove(struct ip_frag *f) {
    TAILQ_REMOVE(&frags, f, listhnd);
    reserved -= f->cur_length;
    --active;
    free(f->data);
    free(f);
}

/* IP fragment "thread" -- this thread is set up to delete fragments for which
   the "death_time" has passed. This is run approximately once every two
   seconds (since death_time is always on the order of seconds). */
static void net_ipv4_frag_job(workqueue_t *wq, workqueue_job_t *job) {
    struct ip_frag *f, *n;
    uint64_t now = timer_ms_gettime64();

    mutex_lock_scoped(&frag_mutex);

    /* Look at each fragment item, and see if the timer has expired. If so,
       remove it. */
    f = TAILQ_FIRST(&frags);

    while(f) {
        n = TAILQ_NEXT(f, listhnd);

        if(f->death_time <= now)
            frag_remove(f);

        f = n;
    }

    job->time_ms = now + IP_FRAG_POLL_PERIOD_MS;
    workqueue_enqueue(wq, job);
}

/* The caller holds frag_mutex. A completed packet is detached before
   dispatch. Do not hold a reassembly lock across a protocol callback. */
static int frag_import(netif_t *src, const void *hdr, unsigned ihl, const uint8_t *data,
                       size_t size, unsigned start, bool more, struct ip_frag *frag) {
    int first = start >> 3;
    int end = start + size;
    int blocks = (end + 7) / 8;

    if((frag->total_length && end > frag->total_length) ||
       (!more && end < frag->cur_length))
        goto discard;
    int present = 0;
    for(int i = first; i < blocks; ++i)
        present += (frag->bitfield[i / 8] >> (i % 8)) & 1;
    if(present) {
        /* A duplicate must be fully covered before comparing stored bytes. */
        if(!frag->v6 && present == blocks - first && end <= frag->cur_length &&
           !memcmp(frag->data + MAX_HEADER + start, data, size)) {
            mutex_unlock(&frag_mutex);
            return 0;
        }
        goto discard;
    }
    if(end > frag->cur_length) {
        size_t extra = end - frag->cur_length;
        /* Reclaim the oldest other incomplete packet first. */
        while(reserved + extra > FRAG_BYTES) {
            struct ip_frag *victim = TAILQ_FIRST(&frags);
            if(victim == frag)
                victim = TAILQ_NEXT(victim, listhnd);
            if(!victim)
                goto discard;
            frag_remove(victim);
        }
        uint8_t *buf = realloc(frag->data, MAX_HEADER + end);
        if(!buf)
            goto discard;
        frag->data = buf;
        reserved += extra;
        frag->cur_length = end;
    }
    if(!start) {
        frag->header_len = ihl;
        memcpy(frag->data + MAX_HEADER - ihl, hdr, ihl);
    }
    memcpy(frag->data + MAX_HEADER + start, data, size);
    for(int i = first; i < blocks; ++i)
        frag->bitfield[i / 8] |= 1u << (i % 8);
    if(!more)
        frag->total_length = end;
    if(frag->total_length && frag->header_len) {
        if(!frag->v6 && frag->total_length + frag->header_len > UINT16_MAX)
            goto discard;
        for(int i = 0; i < (frag->total_length + 7) / 8; ++i)
            if(!(frag->bitfield[i / 8] & (1u << (i % 8))))
                goto incomplete;

        uint8_t *packet = frag->data;
        uint8_t *frame = packet + MAX_HEADER - frag->header_len;
        bool v6 = frag->v6;
        size_t length = frag->total_length + frag->header_len;
        if(v6) {
            ipv6_hdr_t *ip = (ipv6_hdr_t *)frame;
            ip->length = htons(frag->total_length);
            ip->next_header = frag->proto;
        }
        else {
            ip_hdr_t *ip = (ip_hdr_t *)frame;
            ip->length = htons(length);
            ip->flags_frag_offs = 0;
            ip->checksum = 0;
            ip->checksum = net_ipv4_checksum(frame, frag->header_len, 0);
        }
        frag->data = NULL;
        frag_remove(frag);
        mutex_unlock(&frag_mutex);
        int rv = v6 ? net_ipv6_dispatch(src, frame, length, true) :
                      net_ipv4_input_proto(src, (ip_hdr_t *)frame, packet + MAX_HEADER);
        free(packet);
        return rv;
    }
incomplete:
    mutex_unlock(&frag_mutex);
    return 0;
discard:
    frag_remove(frag);
    mutex_unlock(&frag_mutex);
    return -1;
}

/* IPv4 fragmentation procedure. This is basically a direct implementation of
   the example IP fragmentation procedure on pages 26-27 of RFC 791. */
int net_ipv4_frag_send(netif_t *net, ip_hdr_t *hdr, const uint8_t *data,
                       size_t size, int blocking) {
    int ihl = (hdr->version_ihl & 0x0f) << 2;
    if(!net)
        net = net_default_dev;
    if(!net || net->mtu <= ihl) {
        errno = ENETDOWN;
        return -1;
    }
    size_t mtu = net->mtu - ihl;
    if(size <= mtu)
        return net_ipv4_send_packet_mode(net, hdr, data, size, blocking);
    if(ihl != sizeof(*hdr) || mtu < 8 || (ntohs(hdr->flags_frag_offs) & 0x4000)) {
        errno = EMSGSIZE;
        return -1;
    }

    /* Transmit whole 8-byte blocks except at the tail, with constant stack
       usage even on small-MTU links. */
    ip_hdr_t piece = *hdr;
    size_t offset = 0;
    while(offset < size) {
        size_t count = size - offset;
        if(count > mtu)
            count = mtu & ~(size_t)7;
        piece.flags_frag_offs = htons((offset >> 3) | (offset + count < size ? 0x2000 : 0));
        piece.length = htons(ihl + count);
        piece.checksum = 0;
        piece.checksum = net_ipv4_checksum((uint8_t *)&piece, ihl, 0);
        if(net_ipv4_send_packet_mode(net, &piece, data + offset, count, blocking) < 0)
            return -1;
        offset += count;
    }
    return 0;
}

static int reassemble(netif_t *net, bool v6, const void *ip, unsigned ihl,
                      const uint8_t *data, size_t size, unsigned start, bool more,
                      uint32_t id, uint8_t proto, const struct in6_addr *src,
                      const struct in6_addr *dst) {
    struct ip_frag *f;
    if(!size || (more && (size & 7)) ||
       start + size > UINT16_MAX - (v6 ? 0 : sizeof(ip_hdr_t)))
        return -1;
    if(mutex_lock_irqsafe(&frag_mutex))
        return -1;
    TAILQ_FOREACH(f, &frags, listhnd) {
        if(f->iface == net && f->v6 == v6 && f->ident == id &&
           (v6 || f->proto == proto) && !memcmp(src, &f->src, sizeof(*src)) &&
           !memcmp(dst, &f->dst, sizeof(*dst))) {
            if(f->proto != proto) {
                frag_remove(f);
                mutex_unlock(&frag_mutex);
                return -1;
            }
            return frag_import(net, ip, ihl, data, size, start, more, f);
        }
    }
    if(active == FRAG_LIMIT)
        frag_remove(TAILQ_FIRST(&frags));
    f = calloc(1, sizeof(*f));
    if(!f) {
        mutex_unlock(&frag_mutex);
        errno = ENOBUFS;
        return -1;
    }
    ++active;
    f->iface = net;
    f->v6 = v6;
    f->death_time = timer_ms_gettime64() + (v6 ? 60000 : 30000);
    f->src = *src;
    f->dst = *dst;
    f->ident = id;
    f->proto = proto;
    TAILQ_INSERT_TAIL(&frags, f, listhnd);
    return frag_import(net, ip, ihl, data, size, start, more, f);
}

int net_ipv4_reassemble(netif_t *net, const ip_hdr_t *ip, const uint8_t *data,
                        size_t size) {
    uint16_t flags = ntohs(ip->flags_frag_offs);
    if(!(flags & 0x3fff))
        return net_ipv4_input_proto(net, ip, data);
    struct in6_addr src = IN6ADDR_ANY_INIT, dst = IN6ADDR_ANY_INIT;
    src.__s6_addr.__s6_addr32[3] = ip->src;
    dst.__s6_addr.__s6_addr32[3] = ip->dest;
    return reassemble(net, false, ip, (ip->version_ihl & 15) * 4, data, size,
                      (flags & 0x1fff) * 8, flags & 0x2000, ip->packet_id,
                      ip->protocol, &src, &dst);
}

int net_ipv6_reassemble(netif_t *net, const ipv6_hdr_t *ip,
                        const uint8_t *data, size_t size) {
    if(size < sizeof(ipv6_frag_hdr_t))
        return -1;
    const ipv6_frag_hdr_t *part = (const ipv6_frag_hdr_t *)data;
    if(part->protocol == IPV6_HDR_EXT_FRAGMENT)
        return -1;
    uint16_t flags = ntohs(part->offset);
    /* RFC 6946. Atomic fragments never consume or evict a queue entry,
       even when a pending datagram has the same identification. */
    if(!(flags & 0xfff9)) {
        size_t len = size - sizeof(*part);
        if(len > UINT16_MAX)
            return -1;
        ipv6_hdr_t *packet = malloc(sizeof(*packet) + len);
        if(!packet)
            return -1;
        memcpy(packet, ip, sizeof(*packet));
        packet->length = htons(len);
        packet->next_header = part->protocol;
        memcpy(packet + 1, data + sizeof(*part), len);
        int rv = net_ipv6_dispatch(net, (const uint8_t *)packet, sizeof(*packet) + len, true);
        free(packet);
        return rv;
    }
    struct in6_addr src = ip->src_addr, dst = ip->dst_addr;
    return reassemble(net, true, ip, sizeof(*ip), data + sizeof(*part),
                      size - sizeof(*part), flags & 0xfff8, flags & 1,
                      part->id, part->protocol, &src, &dst);
}

static workqueue_job_t net_ipv4_frag_wq_job = {
    .cb = net_ipv4_frag_job,
};

int net_ipv4_frag_init(void) {
    if(!initted) {
        TAILQ_INIT(&frags);
        net_ipv4_frag_wq_job.time_ms = timer_ms_gettime64() + IP_FRAG_POLL_PERIOD_MS;
        workqueue_enqueue(net_wq, &net_ipv4_frag_wq_job);
    }

    initted = 1;
    return 0;
}

void net_ipv4_frag_shutdown(void) {
    struct ip_frag *c, *n;

    if(initted) {
        workqueue_cancel(net_wq, &net_ipv4_frag_wq_job);

        c = TAILQ_FIRST(&frags);

        while(c) {
            n = TAILQ_NEXT(c, listhnd);
            frag_remove(c);
            c = n;
        }
    }

    initted = 0;
    TAILQ_INIT(&frags);
}

/* KallistiOS ##version##

   kernel/net/net_multicast.c
   Copyright (C) 2010, 2013 Lawrence Sebald

*/

/* Shared Ethernet filters and default-interface IGMPv2/MLDv1 membership. */

#include <stdint.h>
#include <errno.h>
#include <arpa/inet.h>
#include <kos/timer.h>
#include "net_core.h"
#include "net_ipv4.h"
#include "net_ipv6.h"
#include "net_shutdown_internal.h"
#include <stdlib.h>
#include <string.h>
#include <sys/queue.h>
#include <kos/net.h>
#include <kos/mutex.h>

typedef struct mc_entry {
    LIST_ENTRY(mc_entry)    entry;
    uint8_t                 mac[6];
    unsigned                refs;
} mc_entry_t;

LIST_HEAD(mc_list, mc_entry);
static struct mc_list multicasts = LIST_HEAD_INITIALIZER(0);
static int mc_count = 0;
static mutex_t mc_mutex = MUTEX_INITIALIZER;

static int multicast_commit(void) {
    mc_entry_t *i;
    int tmp = 0;
    uint8_t macs[(mc_count ? mc_count : 1) * 6];

    if(!net_default_dev || !net_default_dev->if_set_mc || net_shutdown_admission_closed()) {
        return 0;
    }

    /* Add each one into the list */
    LIST_FOREACH(i, &multicasts, entry) {
        memcpy(&macs[6 * tmp++], i->mac, 6);
    }

    /* Commit the final result to the card */
    return net_default_dev->if_set_mc(net_default_dev, macs, tmp);
}

int net_multicast_add(const uint8_t mac[6]) {
    mc_entry_t *ent;

    ent = (mc_entry_t *)malloc(sizeof(mc_entry_t));

    if(!ent) {
        return -1;
    }

    memcpy(ent->mac, mac, 6);

    if(mutex_lock_irqsafe(&mc_mutex)) {
        free(ent);
        return -1;
    }

    mc_entry_t *existing;
    LIST_FOREACH(existing, &multicasts, entry) {
        if(!memcmp(existing->mac, mac, 6)) {
            ++existing->refs;
            mutex_unlock(&mc_mutex);
            free(ent);
            return 0;
        }
    }
    ent->refs = 1;
    LIST_INSERT_HEAD(&multicasts, ent, entry);
    ++mc_count;

    if(multicast_commit() < 0) {
        LIST_REMOVE(ent, entry);
        --mc_count;
        mutex_unlock(&mc_mutex);
        free(ent);
        errno = EIO;
        return -1;
    }
    mutex_unlock(&mc_mutex);

    return 0;
}

int net_multicast_del(const uint8_t mac[6]) {
    mc_entry_t *i, *tmp;

    if(mutex_lock_irqsafe(&mc_mutex))
        return -1;

    /* Look for the one in question */
    i = LIST_FIRST(&multicasts);

    while(i) {
        tmp = LIST_NEXT(i, entry);

        if(!memcmp(mac, i->mac, 6)) {
            if(!--i->refs) {
                LIST_REMOVE(i, entry);
                free(i);
                --mc_count;
            }
            break;
        }

        i = tmp;
    }

    multicast_commit();

    mutex_unlock(&mc_mutex);

    return 0;
}

int net_multicast_check(const uint8_t mac[6]) {
    mc_entry_t *i;
    int rv = 0;

    if(mutex_lock_irqsafe(&mc_mutex))
        return -1;

    /* Look for the one in question */
    LIST_FOREACH(i, &multicasts, entry) {
        if(!memcmp(mac, i->mac, 6)) {
            rv = 1;
            break;
        }
    }

    mutex_unlock(&mc_mutex);
    return rv;
}

/* IGMPv2 and MLDv1 host reports. Never transmit under the group lock.
   Different IP groups can alias one Ethernet filter. */
struct membership {
    struct in6_addr addr;
    unsigned refs, reports;
    uint64_t due;
    bool last;
};
static struct membership groups[NET_GROUP_LIMIT];
static unsigned memberships;
static mutex_t group_lock = MUTEX_INITIALIZER;
static const uint8_t all_hosts[6] = {1, 0, 0x5e, 0, 0, 1};

static void group_report(const struct in6_addr *group, bool leave) {
    netif_t *net = net_default_dev;
    if(!net || net_shutdown_admission_closed())
        return;
    if(IN6_IS_ADDR_V4MAPPED(group)) {
        struct {
            ip_hdr_t ip;
            uint8_t alert[4];
        } header = { .alert = {148, 4, 0, 0} };
        uint8_t msg[8] = { leave ? 0x17 : 0x16 };
        memcpy(msg + 4, group->s6_addr + 12, 4);
        uint16_t sum = net_ipv4_checksum(msg, sizeof(msg), 0);
        memcpy(msg + 2, &sum, 2);
        header.ip.version_ihl = 0x46;
        header.ip.length = htons(sizeof(header) + sizeof(msg));
        header.ip.ttl = 1;
        header.ip.protocol = 2;
        memcpy(&header.ip.src, net->ip_addr, 4);
        memcpy(&header.ip.dest, msg + 4, 4);
        if(leave)
            header.ip.dest = htonl(0xe0000002);
        header.ip.checksum = net_ipv4_checksum((const uint8_t *)&header, sizeof(header), 0);
        net_ipv4_send_packet(net, &header.ip, msg, sizeof(msg));
    }
    else {
        struct in6_addr dst = leave ? in6addr_linklocal_allrouters : *group;
        uint8_t msg[32] = {58, 0, 5, 2, 0, 0, 1, 0};
        msg[8] = leave ? 132 : 131;
        memcpy(msg + 16, group, 16);
        uint16_t sum = net_ipv6_checksum_pseudo(&net->ip6_lladdr, &dst, 24, 58);
        sum = net_ipv4_checksum(msg + 8, 24, sum);
        memcpy(msg + 10, &sum, 2);
        net_ipv6_send(net, msg, sizeof(msg), 1, 0, IPV6_HDR_EXT_HOP_BY_HOP,
                      &net->ip6_lladdr, &dst);
    }
}

static bool reportable(const struct in6_addr *a) {
    if(IN6_IS_ADDR_V4MAPPED(a))
        return a->__s6_addr.__s6_addr32[3] != htonl(0xe0000001);
    return (a->s6_addr[1] & 15) > 1 &&
           memcmp(a, &in6addr_linklocal_allnodes, 16);
}

int net_group_change(const struct in6_addr *a, bool join) {
    if(mutex_lock_irqsafe(&group_lock))
        return -1;
    struct membership *g = NULL;
    for(unsigned i = 0; i < NET_GROUP_LIMIT; ++i) {
        if(!memcmp(&groups[i].addr, a, 16)) {
            g = groups + i;
            break;
        }
        if(!groups[i].refs && !groups[i].due)
            g = groups + i;
    }
    if(!g || (join && memberships == NET_GROUP_LIMIT) || (!join && !g->refs)) {
        mutex_unlock(&group_lock);
        errno = join ? ENOBUFS : EADDRNOTAVAIL;
        return -1;
    }
    bool v4 = IN6_IS_ADDR_V4MAPPED(a);
    const uint8_t *d = a->s6_addr + 12;
    uint8_t mac[6] = {0x33, 0x33, d[0], d[1], d[2], d[3]};
    if(v4) {
        mac[0] = 1;
        mac[1] = 0;
        mac[2] = 0x5e;
        mac[3] &= 0x7f;
    }
    if(join) {
        if(!g->refs) {
            if(net_multicast_add(mac) < 0) {
                mutex_unlock(&group_lock);
                return -1;
            }
            *g = (struct membership){ .addr = *a };
            if(net_default_dev && reportable(a)) {
                g->reports = 2;
                g->due = 1;
            }
        }
        ++g->refs;
        ++memberships;
    }
    else {
        --memberships;
        if(!--g->refs) {
            net_multicast_del(mac);
            g->due = g->last ? 1 : 0;
            g->reports = 0;
        }
    }
    mutex_unlock(&group_lock);
    return 0;
}

void net_group_input(const uint8_t *data, size_t size, bool v6) {
    if(size < (v6 ? 24u : 8u))
        return;
    bool query = data[0] == (v6 ? 130 : 0x11);
    if(!query && data[0] != (v6 ? 131 : 0x16))
        return;
    unsigned wait = v6 ? ((data[4] << 8) | data[5]) : (data[1] ? data[1] * 100u : 10000u);
    const uint8_t *addr = data + (v6 ? 8 : 4);
    const uint8_t zero[16] = {0};
    unsigned len = v6 ? 16 : 4;
    bool general = query && !memcmp(addr, zero, len);
    if(mutex_lock_irqsafe(&group_lock))
        return;
    for(unsigned i = 0; i < NET_GROUP_LIMIT; ++i) {
        struct membership *g = groups + i;
        if(!g->refs || v6 != !!IN6_IS_ADDR_MULTICAST(&g->addr) || !reportable(&g->addr))
            continue;
        if(!general && memcmp(addr, g->addr.s6_addr + 16 - len, len))
            continue;
        if(query) {
            uint64_t due = timer_ms_gettime64() + 1 + (unsigned)rand() % (wait + 1);
            if(!g->due || due < g->due)
                g->due = due;
            if(!g->reports)
                g->reports = 1;
        }
        else {
            g->due = 0;
            g->last = false;
            g->reports = 0;
        }
    }
    mutex_unlock(&group_lock);
}

static void report_job(workqueue_t *wq, workqueue_job_t *job) {
    uint64_t now = timer_ms_gettime64();
    mutex_lock(&group_lock);
    for(unsigned i = 0; i < NET_GROUP_LIMIT; ++i) {
        struct membership *g = groups + i;
        if(!g->due || now < g->due)
            continue;
        struct in6_addr addr = g->addr;
        bool leave = !g->refs;
        g->last = !leave;
        g->due = !leave && --g->reports ? now + 1000 : 0;
        mutex_unlock(&group_lock);
        group_report(&addr, leave);
        mutex_lock(&group_lock);
    }
    mutex_unlock(&group_lock);
    job->time_ms = now + 100;
    workqueue_enqueue(wq, job);
}

static workqueue_job_t report_timer = { .cb = report_job };

int net_multicast_init(void) {
    if(net_default_dev && net_wq) {
        net_multicast_add(all_hosts);
        report_timer.time_ms = timer_ms_gettime64() + 100;
        workqueue_enqueue(net_wq, &report_timer);
    }
    return 0;
}

void net_multicast_shutdown(void) {
    mc_entry_t *i, *tmp;

    if(net_wq)
        workqueue_cancel(net_wq, &report_timer);
    memset(groups, 0, sizeof(groups));
    memberships = 0;
    /* Free all entries */
    i = LIST_FIRST(&multicasts);

    while(i) {
        tmp = LIST_NEXT(i, entry);
        free(i);
        i = tmp;
    }

    LIST_INIT(&multicasts);
    mc_count = 0;

    /* Checked shutdown has already retired the interface. */
    if(!net_shutdown_admission_closed() && net_default_dev && net_default_dev->if_set_mc) {
        net_default_dev->if_set_mc(net_default_dev, NULL, 0);
    }
}

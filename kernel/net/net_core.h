/* KallistiOS ##version##

   kernel/net/net_core.h
   Copyright (C) 2026 Paul Cercueil

*/

#ifndef __LOCAL_NET_CORE_H
#define __LOCAL_NET_CORE_H

#include <kos/cdefs.h>

__BEGIN_DECLS

#include <kos/workqueue.h>
#include <kos/net.h>
#include <netinet/in.h>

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

__END_DECLS

#endif /* !__LOCAL_NET_CORE_H */

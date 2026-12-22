/* KallistiOS ##version##

   kernel/net/net_udp.c
   Copyright (C) 2005, 2006, 2007, 2008, 2009, 2012, 2013, 2014 Lawrence Sebald

*/

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <arpa/inet.h>
#include <kos/net.h>
#include <kos/mutex.h>
#include <kos/cond.h>
#include <sys/queue.h>
#include <kos/fs_socket.h>
#include <sys/socket.h>
#include <netinet/udp.h>
#include <netinet/udplite.h>

#include "net_core.h"
#include "net_sockopt.h"
#include "net_ipv4.h"
#include "net_ipv6.h"

#if __GNUC__ >= 9
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Waddress-of-packed-member"
#endif

/* Default hop limit (or ttl for IPv4) for new sockets */
#define UDP_DEFAULT_HOPS    64

typedef struct {
    uint16_t src_port __packed;
    uint16_t dst_port __packed;
    uint16_t length __packed;
    uint16_t checksum __packed;
} udp_hdr_t;

struct udp_pkt {
    TAILQ_ENTRY(udp_pkt) pkt_queue;
    struct sockaddr_in6 from;
    uint16_t datasize;
    uint8_t data[];
};

TAILQ_HEAD(udp_pkt_queue, udp_pkt);

#define UDPSOCK_NO_CHECKSUM 0x00000001
#define UDPSOCK_LITE_RCVCOV 0x00000002

struct udp_sock {
    struct net_options opt;
    LIST_ENTRY(udp_sock) sock_list;
    struct sockaddr_in6 local_addr;
    struct sockaddr_in6 remote_addr;

    uint32_t flags;
    uint32_t int_flags;
    int domain;
    int proto;
    struct in6_addr groups[8];
    unsigned group_count;
    int group_hops;
    bool group_loop;
    uint32_t path_mtu;
    uint64_t mtu_expiry;
    int hop_limit;
    int tos;
    uintptr_t poll_key;

    struct {
        uint16_t send_cscov;
        uint16_t recv_cscov;
    } udp_lite;

    struct udp_pkt_queue packets;
    condvar_t ready;
    size_t bytes, limit;
    unsigned records, readers;
    bool closing;
};

LIST_HEAD(udp_sock_list, udp_sock);

static struct udp_sock_list net_udp_sockets = LIST_HEAD_INITIALIZER(0);
static mutex_t udp_mutex = MUTEX_INITIALIZER;
static size_t buffered;
static net_udp_stats_t udp_stats = { 0 };

static int net_udp_send_raw(netif_t *net, const struct sockaddr_in6 *src,
                            const struct sockaddr_in6 *dst, const uint8_t *data,
                            size_t size, bool loop, int hops, int tos,
                            uint32_t iflags, int proto, uint16_t cscov, int blocking);

static int net_udp_accept(net_socket_t *hnd, struct sockaddr *addr,
                          socklen_t *addr_len) {
    (void)hnd;
    (void)addr;
    (void)addr_len;
    errno = EOPNOTSUPP;
    return -1;
}

/* All comparisons use network byte order. Keep explicit binds, connect
   and first send on the same finite ephemeral port allocator. */
static int udp_bind_port(struct udp_sock *sock, struct sockaddr_in6 *addr) {
    static unsigned next = 49152;
    unsigned attempts = addr->sin6_port ? 1 : 16384;
    while(attempts--) {
        uint16_t port = addr->sin6_port;
        if(!port) {
            port = htons(next);
            if(++next > 65535)
                next = 49152;
        }
        struct udp_sock *it;
        LIST_FOREACH(it, &net_udp_sockets, sock_list) {
            if(it == sock || it->proto != sock->proto || it->local_addr.sin6_port != port)
                continue;
            if(it->domain != sock->domain && ((it->flags | sock->flags) & FS_SOCKET_V6ONLY))
                continue;
            if(addr->sin6_port && sock->opt.reuse && it->opt.reuse)
                continue;
            if(IN6_IS_ADDR_UNSPECIFIED(&addr->sin6_addr) ||
               IN6_IS_ADDR_UNSPECIFIED(&it->local_addr.sin6_addr) ||
               !memcmp(&it->local_addr.sin6_addr, &addr->sin6_addr, sizeof(struct in6_addr)))
                break;
        }
        if(!it) {
            addr->sin6_port = port;
            addr->sin6_family = AF_INET6;
            return 0;
        }
    }
    errno = EADDRINUSE;
    return -1;
}

static int net_udp_bind(net_socket_t *hnd, const struct sockaddr *addr,
                        socklen_t addr_len) {
    struct udp_sock *udpsock;
    struct sockaddr_in *realaddr4;
    struct sockaddr_in6 realaddr6;

    /* Verify the parameters sent in first */
    if(addr == NULL) {
        errno = EDESTADDRREQ;
        return -1;
    }

    switch(addr->sa_family) {
        case AF_INET:

            if(addr_len != sizeof(struct sockaddr_in)) {
                errno = EINVAL;
                return -1;
            }

            /* Grab the IPv4 address struct and convert it to IPv6 */
            realaddr4 = (struct sockaddr_in *)addr;
            memset(&realaddr6, 0, sizeof(struct sockaddr_in6));
            realaddr6.sin6_family = AF_INET6;
            realaddr6.sin6_port = realaddr4->sin_port;

            if(realaddr4->sin_addr.s_addr != INADDR_ANY) {
                realaddr6.sin6_addr.__s6_addr.__s6_addr16[5] = 0xFFFF;
                realaddr6.sin6_addr.__s6_addr.__s6_addr32[3] =
                    realaddr4->sin_addr.s_addr;
            }
            else {
                realaddr6.sin6_addr = in6addr_any;
            }

            break;

        case AF_INET6:

            if(addr_len != sizeof(struct sockaddr_in6)) {
                errno = EINVAL;
                return -1;
            }

            realaddr6 = *((struct sockaddr_in6 *)addr);
            break;

        default:
            errno = EAFNOSUPPORT;
            return -1;
    }

    if(mutex_lock_irqsafe(&udp_mutex))
        return -1;

    udpsock = (struct udp_sock *)hnd->data;

    if(udpsock == NULL) {
        mutex_unlock(&udp_mutex);
        errno = EBADF;
        return -1;
    }

    /* Make sure the address family we're binding to matches that which is set
       on the socket itself */
    if(addr->sa_family != udpsock->domain) {
        mutex_unlock(&udp_mutex);
        errno = EINVAL;
        return -1;
    }

    if(udpsock->local_addr.sin6_port ||
       ((udpsock->flags & FS_SOCKET_V6ONLY) && IN6_IS_ADDR_V4MAPPED(&realaddr6.sin6_addr))) {
        mutex_unlock(&udp_mutex);
        errno = EINVAL;
        return -1;
    }
    if(udp_bind_port(udpsock, &realaddr6) < 0) {
        mutex_unlock(&udp_mutex);
        return -1;
    }
    udpsock->local_addr = realaddr6;
    mutex_unlock(&udp_mutex);

    return 0;
}

static int net_udp_connect(net_socket_t *hnd, const struct sockaddr *addr,
                           socklen_t addr_len) {
    struct udp_sock *udpsock;
    struct sockaddr_in *realaddr4;
    struct sockaddr_in6 realaddr6;

    if(addr == NULL) {
        errno = EDESTADDRREQ;
        return -1;
    }

    switch(addr->sa_family) {
        case AF_INET:

            if(addr_len != sizeof(struct sockaddr_in)) {
                errno = EINVAL;
                return -1;
            }

            /* Grab the IPv4 address struct and convert it to IPv6 */
            realaddr4 = (struct sockaddr_in *)addr;

            if(realaddr4->sin_addr.s_addr == INADDR_ANY) {
                errno = EADDRNOTAVAIL;
                return -1;
            }

            memset(&realaddr6, 0, sizeof(struct sockaddr_in6));
            realaddr6.sin6_family = AF_INET6;
            realaddr6.sin6_port = realaddr4->sin_port;
            realaddr6.sin6_addr.__s6_addr.__s6_addr16[5] = 0xFFFF;
            realaddr6.sin6_addr.__s6_addr.__s6_addr32[3] =
                realaddr4->sin_addr.s_addr;
            break;

        case AF_INET6:

            if(addr_len != sizeof(struct sockaddr_in6)) {
                errno = EINVAL;
                return -1;
            }

            realaddr6 = *((struct sockaddr_in6 *)addr);
            break;

        default:
            errno = EAFNOSUPPORT;
            return -1;
    }

    if(mutex_lock_irqsafe(&udp_mutex))
        return -1;

    udpsock = (struct udp_sock *)hnd->data;

    if(udpsock == NULL) {
        mutex_unlock(&udp_mutex);
        errno = EBADF;
        return -1;
    }

    /* Make sure the address family we're binding to matches that which is set
       on the socket itself */
    if(addr->sa_family != udpsock->domain) {
        mutex_unlock(&udp_mutex);
        errno = EINVAL;
        return -1;
    }

    /* Make sure the socket isn't already connected */
    if(!IN6_IS_ADDR_UNSPECIFIED(&udpsock->remote_addr.sin6_addr)) {
        mutex_unlock(&udp_mutex);
        errno = EISCONN;
        return -1;
    }

    /* Make sure we have a valid address to connect to */
    if(IN6_IS_ADDR_UNSPECIFIED(&realaddr6.sin6_addr) ||
            realaddr6.sin6_port == 0) {
        mutex_unlock(&udp_mutex);
        errno = EADDRNOTAVAIL;
        return -1;
    }

    if((udpsock->flags & FS_SOCKET_V6ONLY) && IN6_IS_ADDR_V4MAPPED(&realaddr6.sin6_addr)) {
        mutex_unlock(&udp_mutex);
        errno = EAFNOSUPPORT;
        return -1;
    }
    if(!udpsock->local_addr.sin6_port && udp_bind_port(udpsock, &udpsock->local_addr) < 0) {
        mutex_unlock(&udp_mutex);
        return -1;
    }

    /* "Connect" to the specified address */
    udpsock->remote_addr = realaddr6;

    mutex_unlock(&udp_mutex);

    return 0;
}

static int net_udp_listen(net_socket_t *hnd, int backlog) {
    (void)hnd;
    (void)backlog;
    errno = EOPNOTSUPP;
    return -1;
}

static ssize_t net_udp_recvfrom(net_socket_t *hnd, void *buffer, size_t length,
                                int flags, struct sockaddr *addr,
                                socklen_t *addr_len) {
    struct udp_sock *udpsock;
    struct udp_pkt *pkt;

    if(mutex_lock_irqsafe(&udp_mutex))
        return -1;

    udpsock = (struct udp_sock *)hnd->data;

    if(udpsock == NULL) {
        mutex_unlock(&udp_mutex);
        errno = EBADF;
        return -1;
    }

    if(udpsock->flags & (SHUT_RD << 24)) {
        mutex_unlock(&udp_mutex);
        return 0;
    }

    if((buffer == NULL && length) || (addr != NULL && addr_len == NULL)) {
        mutex_unlock(&udp_mutex);
        errno = EFAULT;
        return -1;
    }

    if(!udpsock->opt.error && TAILQ_EMPTY(&udpsock->packets) &&
       ((udpsock->flags & FS_SOCKET_NONBLOCK) || (flags & MSG_DONTWAIT) ||
        irq_inside_int())) {
        mutex_unlock(&udp_mutex);
        errno = EWOULDBLOCK;
        return -1;
    }

    uint64_t deadline = net_deadline(udpsock->opt.receive_ms);
    while(TAILQ_EMPTY(&udpsock->packets)) {
        if(udpsock->opt.error) {
            errno = udpsock->opt.error;
            udpsock->opt.error = 0;
            mutex_unlock(&udp_mutex);
            return -1;
        }
        ++udpsock->readers;
        int rv = net_wait(&udpsock->ready, &udp_mutex, deadline);
        --udpsock->readers;
        if(udpsock->closing) {
            if(!udpsock->readers)
                free(udpsock);
            mutex_unlock(&udp_mutex);
            errno = EBADF;
            return -1;
        }
        if(rv < 0 || (udpsock->flags & (SHUT_RD << 24))) {
            mutex_unlock(&udp_mutex);
            return rv < 0 ? -1 : 0;
        }
    }

    pkt = TAILQ_FIRST(&udpsock->packets);

    if(length > pkt->datasize)
        length = pkt->datasize;
    if(length)
        memcpy(buffer, pkt->data, length);

    if(addr != NULL) {
        if(udpsock->domain == AF_INET) {
            struct sockaddr_in realaddr;

            memset(&realaddr, 0, sizeof(struct sockaddr_in));
            realaddr.sin_family = AF_INET;
            realaddr.sin_addr.s_addr =
                pkt->from.sin6_addr.__s6_addr.__s6_addr32[3];
            realaddr.sin_port = pkt->from.sin6_port;

            if(*addr_len < sizeof(struct sockaddr_in)) {
                memcpy(addr, &realaddr, *addr_len);
            }
            else {
                memcpy(addr, &realaddr, sizeof(struct sockaddr_in));
                *addr_len = sizeof(struct sockaddr_in);
            }
        }
        else if(udpsock->domain == AF_INET6) {
            struct sockaddr_in6 realaddr6;

            memset(&realaddr6, 0, sizeof(struct sockaddr_in6));
            realaddr6.sin6_family = AF_INET6;
            realaddr6.sin6_addr = pkt->from.sin6_addr;
            realaddr6.sin6_port = pkt->from.sin6_port;

            if(*addr_len < sizeof(struct sockaddr_in6)) {
                memcpy(addr, &realaddr6, *addr_len);
            }
            else {
                memcpy(addr, &realaddr6, sizeof(struct sockaddr_in6));
                *addr_len = sizeof(struct sockaddr_in6);
            }
        }
    }

    /* Remove the packet if we're pulling data out of the queue. */
    if(flags & MSG_PEEK) {
        if(udpsock->readers)
            cond_signal(&udpsock->ready);
    }
    else {
        TAILQ_REMOVE(&udpsock->packets, pkt, pkt_queue);
        buffered -= sizeof(*pkt) + pkt->datasize;
        udpsock->bytes -= pkt->datasize;
        --udpsock->records;
        free(pkt);
    }

    mutex_unlock(&udp_mutex);

    return length;
}

static ssize_t net_udp_sendto(net_socket_t *hnd, const void *message,
                              size_t length, int flags,
                              const struct sockaddr *addr, socklen_t addr_len) {
    struct udp_sock *udpsock;
    struct sockaddr_in *realaddr;
    struct sockaddr_in6 realaddr6;
    uint32_t iflags;
    bool loop;
    int hops, proto, tos;
    uint16_t cscov;
    struct sockaddr_in6 local_addr;

    if(mutex_lock_irqsafe(&udp_mutex))
        return -1;

    udpsock = (struct udp_sock *)hnd->data;

    if(udpsock == NULL) {
        errno = EBADF;
        goto err;
    }

    if(udpsock->flags & (SHUT_WR << 24)) {
        errno = EPIPE;
        goto err;
    }

    if(!IN6_IS_ADDR_UNSPECIFIED(&udpsock->remote_addr.sin6_addr) &&
       udpsock->remote_addr.sin6_port != 0) {
        if(addr) {
            errno = EISCONN;
            goto err;
        }

        if(udpsock->opt.error) {
            errno = udpsock->opt.error;
            udpsock->opt.error = 0;
            goto err;
        }
        realaddr6 = udpsock->remote_addr;
        if(udpsock->path_mtu && timer_ms_gettime64() < udpsock->mtu_expiry &&
           length > udpsock->path_mtu - (IN6_IS_ADDR_V4MAPPED(&realaddr6.sin6_addr) ? 28 : 48)) {
            errno = EMSGSIZE;
            goto err;
        }
    }
    else if(addr == NULL) {
        errno = EDESTADDRREQ;
        goto err;
    }
    else if(addr->sa_family != udpsock->domain) {
        errno = EAFNOSUPPORT;
        goto err;
    }
    else if(udpsock->domain == AF_INET6) {
        if(addr_len != sizeof(struct sockaddr_in6)) {
            errno = EINVAL;
            goto err;
        }

        realaddr6 = *((struct sockaddr_in6 *)addr);
    }
    else if(udpsock->domain == AF_INET) {
        if(addr_len != sizeof(struct sockaddr_in)) {
            errno = EINVAL;
            goto err;
        }

        realaddr = (struct sockaddr_in *)addr;
        memset(&realaddr6, 0, sizeof(struct sockaddr_in6));
        realaddr6.sin6_family = AF_INET6;
        realaddr6.sin6_addr.__s6_addr.__s6_addr16[5] = 0xFFFF;
        realaddr6.sin6_addr.__s6_addr.__s6_addr32[3] =
            realaddr->sin_addr.s_addr;
        realaddr6.sin6_port = realaddr->sin_port;
    }
    else {
        /* Shouldn't be able to get here... */
        errno = EBADF;
        goto err;
    }

    if(message == NULL && length) {
        errno = EFAULT;
        goto err;
    }

    if(IN6_IS_ADDR_V4MAPPED(&realaddr6.sin6_addr) && !udpsock->opt.broadcast) {
        const uint8_t *dst = &realaddr6.sin6_addr.s6_addr[12];
        if(realaddr6.sin6_addr.__s6_addr.__s6_addr32[3] == INADDR_BROADCAST ||
           (net_default_dev && memcmp(dst, net_default_dev->broadcast, 4) == 0)) {
            errno = EACCES;
            goto err;
        }
    }

    if(!realaddr6.sin6_port || ((udpsock->flags & FS_SOCKET_V6ONLY) &&
                               IN6_IS_ADDR_V4MAPPED(&realaddr6.sin6_addr))) {
        errno = EINVAL;
        goto err;
    }
    if(!udpsock->local_addr.sin6_port && udp_bind_port(udpsock, &udpsock->local_addr) < 0)
        goto err;

    local_addr = udpsock->local_addr;
    loop = udpsock->group_loop;
    int blocking = ((flags & MSG_DONTWAIT) || (udpsock->flags & FS_SOCKET_NONBLOCK))
                   ? NETIF_NOBLOCK : NETIF_BLOCK;
    iflags = udpsock->int_flags;
    hops = net_is_group(&realaddr6.sin6_addr) ? udpsock->group_hops : udpsock->hop_limit;
    proto = udpsock->proto;
    tos = udpsock->tos;
    cscov = udpsock->udp_lite.send_cscov;
    mutex_unlock(&udp_mutex);

    return net_udp_send_raw(NULL, &local_addr, &realaddr6,
                            (const uint8_t *)message, length, loop, hops, tos,
                            iflags, proto, cscov, blocking);
err:
    mutex_unlock(&udp_mutex);
    return -1;
}

static int net_udp_shutdownsock(net_socket_t *hnd, int how) {
    struct udp_sock *udpsock;

    if(mutex_lock_irqsafe(&udp_mutex))
        return -1;

    udpsock = (struct udp_sock *)hnd->data;

    if(udpsock == NULL) {
        mutex_unlock(&udp_mutex);
        errno = EBADF;
        return -1;
    }

    if(!how || (how & 0xFFFFFFFC)) {
        mutex_unlock(&udp_mutex);
        errno = EINVAL;
        return -1;
    }

    uintptr_t key = udpsock->poll_key;
    udpsock->flags |= (how << 24);
    if(how & SHUT_RD)
        cond_broadcast(&udpsock->ready);

    mutex_unlock(&udp_mutex);
    if(how & SHUT_RD)
        __poll_socket_event(key, POLLRDNORM);

    return 0;
}

static int net_udp_socket(net_socket_t *hnd, int domain, int type, int proto) {
    struct udp_sock *udpsock;

    (void)type;
    (void)proto;

    udpsock = (struct udp_sock *)malloc(sizeof(struct udp_sock));

    if(udpsock == NULL) {
        errno = ENOMEM;
        return -1;
    }

    if(!proto) {
        proto = IPPROTO_UDP;
    }
    else if(proto != IPPROTO_UDP && proto != IPPROTO_UDPLITE) {
        free(udpsock);
        errno = EPROTONOSUPPORT;
        return -1;
    }

    memset(udpsock, 0, sizeof(struct udp_sock));
    TAILQ_INIT(&udpsock->packets);
    udpsock->ready = (condvar_t)COND_INITIALIZER;
    udpsock->limit = 65536;
    udpsock->group_hops = 1;
    udpsock->group_loop = true;
    udpsock->poll_key = (uintptr_t)hnd;
    udpsock->domain = domain;
    udpsock->proto = proto;
    udpsock->hop_limit = UDP_DEFAULT_HOPS;

    if(mutex_lock_irqsafe(&udp_mutex)) {
        free(udpsock);
        return -1;
    }

    LIST_INSERT_HEAD(&net_udp_sockets, udpsock, sock_list);
    hnd->data = udpsock;
    mutex_unlock(&udp_mutex);

    return 0;
}

static void net_udp_close(net_socket_t *hnd) {
    struct udp_sock *udpsock;
    struct udp_pkt *pkt;
    struct udp_pkt *it;

    if(mutex_lock_irqsafe(&udp_mutex))
        return;

    udpsock = (struct udp_sock *)hnd->data;

    if(udpsock == NULL) {
        mutex_unlock(&udp_mutex);
        errno = EBADF;
        return;
    }

    it = udpsock->packets.tqh_first;
    while(it) {
        pkt = it;
        it = it->pkt_queue.tqe_next;

        buffered -= sizeof(*pkt) + pkt->datasize;
        udpsock->bytes -= pkt->datasize;
        --udpsock->records;
        TAILQ_REMOVE(&udpsock->packets, pkt, pkt_queue);
        free(pkt);
    }

    while(udpsock->group_count)
        net_group_change(&udpsock->groups[--udpsock->group_count], false);
    LIST_REMOVE(udpsock, sock_list);
    hnd->data = NULL;
    udpsock->closing = true;
    if(udpsock->readers)
        cond_broadcast(&udpsock->ready);
    else
        free(udpsock);
    mutex_unlock(&udp_mutex);
}

static unsigned group_index(const struct udp_sock *s, const struct in6_addr *addr) {
    for(unsigned i = 0; i < s->group_count; ++i)
        if(!memcmp(&s->groups[i], addr, sizeof(*addr)))
            return i;
    return s->group_count;
}

static bool local_interface(uint32_t ip) {
    return ip == INADDR_ANY ||
           ip == htonl(net_ipv4_address(net_default_dev ? net_default_dev->ip_addr :
                                                         net_loop_if.ip_addr));
}

static int udp_membership(struct udp_sock *s, int option, const void *arg, socklen_t len) {
    struct in6_addr addr = IN6ADDR_ANY_INIT;
    bool join = option == IP_ADD_MEMBERSHIP || option == IPV6_JOIN_GROUP;
    if(s->domain == AF_INET) {
        struct ip_mreq req;
        if(len != sizeof(req))
            goto invalid;
        memcpy(&req, arg, sizeof(req));
        if(!local_interface(req.imr_interface.s_addr))
            goto invalid;
        addr.s6_addr[10] = addr.s6_addr[11] = 255;
        addr.__s6_addr.__s6_addr32[3] = req.imr_multiaddr.s_addr;
    }
    else {
        struct ipv6_mreq req;
        if(len != sizeof(req))
            goto invalid;
        memcpy(&req, arg, sizeof(req));
        if(req.ipv6mr_interface || !IN6_IS_ADDR_MULTICAST(&req.ipv6mr_multiaddr))
            goto invalid;
        addr = req.ipv6mr_multiaddr;
    }
    if(!net_is_group(&addr))
        goto invalid;
    unsigned i = group_index(s, &addr);
    if(join && (i != s->group_count || i == 8)) {
        errno = i == 8 ? ENOBUFS : EADDRINUSE;
        return -1;
    }
    if(!join && i == s->group_count) {
        errno = EADDRNOTAVAIL;
        return -1;
    }
    if(net_group_change(&addr, join) < 0)
        return -1;
    if(join)
        s->groups[s->group_count++] = addr;
    else
        s->groups[i] = s->groups[--s->group_count];
    return 0;
invalid:
    errno = EINVAL;
    return -1;
}

static int net_udp_getsockopt(net_socket_t *hnd, int level, int option_name,
                              void *option_value, socklen_t *option_len) {
    struct udp_sock *sock;
    int tmp;

    if(!option_value || !option_len) {
        errno = EFAULT;
        return -1;
    }

    if(mutex_lock_irqsafe(&udp_mutex))
        return -1;

    if(!(sock = (struct udp_sock *)hnd->data)) {
        mutex_unlock(&udp_mutex);
        errno = EBADF;
        return -1;
    }

    switch(level) {
        case SOL_SOCKET:
            switch(option_name) {
                case SO_ERROR:
                    if(*option_len < sizeof(int))
                        goto ret_inval;
                    tmp = sock->opt.error;
                    sock->opt.error = 0;
                    goto copy_int;
                case SO_RCVTIMEO:
                case SO_SNDTIMEO:
                    net_get_timeout(option_name == SO_RCVTIMEO ? sock->opt.receive_ms :
                                    sock->opt.send_ms, option_value, option_len);
                    goto simply_return;
                case SO_REUSEADDR:
                    tmp = sock->opt.reuse;
                    goto copy_int;
                case SO_BROADCAST:
                    tmp = sock->opt.broadcast;
                    goto copy_int;
                case SO_ACCEPTCONN:
                    tmp = 0;
                    goto copy_int;

                case SO_RCVBUF:
                    tmp = sock->limit;
                    goto copy_int;
                case SO_TYPE:
                    tmp = SOCK_DGRAM;
                    goto copy_int;
            }

            break;

        case IPPROTO_IP:
            if(sock->domain != AF_INET)
                goto ret_inval;

            switch(option_name) {
                case IP_MULTICAST_TTL:
                    tmp = sock->group_hops;
                    goto copy_int;
                case IP_MULTICAST_LOOP:
                    tmp = sock->group_loop;
                    goto copy_int;
                case IP_MULTICAST_IF:
                    tmp = 0; /* The default interface. */
                    goto copy_int;
                case IP_TTL:
                    tmp = sock->hop_limit;
                    goto copy_int;
                case IP_TOS:
                    tmp = sock->tos;
                    goto copy_int;
            }

            break;

        case IPPROTO_IPV6:
            if(sock->domain != AF_INET6)
                goto ret_inval;

            switch(option_name) {
                case IPV6_MULTICAST_HOPS:
                    tmp = sock->group_hops;
                    goto copy_int;
                case IPV6_MULTICAST_LOOP:
                    tmp = sock->group_loop;
                    goto copy_int;
                case IPV6_MULTICAST_IF:
                    tmp = 0; /* The default interface. */
                    goto copy_int;
                case IPV6_UNICAST_HOPS:
                    tmp = sock->hop_limit;
                    goto copy_int;

                case IPV6_V6ONLY:
                    tmp = !!(sock->flags & FS_SOCKET_V6ONLY);
                    goto copy_int;
            }

            break;

        case IPPROTO_UDP:
            if(sock->proto != IPPROTO_UDP)
                goto ret_inval;

            switch(option_name) {
                case UDP_NOCHECKSUM:
                    /* UDP/IPv6 packets must always have a checksum. */
                    if(sock->domain == AF_INET6) {
                        tmp = 0;
                        goto copy_int;
                    }

                    tmp = !!(sock->int_flags & UDPSOCK_NO_CHECKSUM);
                    goto copy_int;
            }

            break;

        case IPPROTO_UDPLITE:
            if(sock->proto != IPPROTO_UDPLITE)
                goto ret_inval;

            switch(option_name) {
                case UDPLITE_SEND_CSCOV:
                    tmp = sock->udp_lite.send_cscov;
                    goto copy_int;

                case UDPLITE_RECV_CSCOV:
                    tmp = sock->udp_lite.recv_cscov;
                    goto copy_int;
            }

            break;
    }

    /* If it wasn't handled, return that error. */
    mutex_unlock(&udp_mutex);
    errno = ENOPROTOOPT;
    return -1;

ret_inval:
    mutex_unlock(&udp_mutex);
    errno = EINVAL;
    return -1;

copy_int:
    if(*option_len >= sizeof(int)) {
        memcpy(option_value, &tmp, sizeof(int));
        *option_len = sizeof(int);
    }
    else {
        memcpy(option_value, &tmp, *option_len);
    }

simply_return:
    mutex_unlock(&udp_mutex);
    return 0;
}

static int net_udp_setsockopt(net_socket_t *hnd, int level, int option_name,
                              const void *option_value, socklen_t option_len) {
    struct udp_sock *sock;
    int tmp;

    if(!option_value) {
        errno = EFAULT;
        return -1;
    }

    if(mutex_lock_irqsafe(&udp_mutex))
        return -1;

    if(!(sock = (struct udp_sock *)hnd->data)) {
        mutex_unlock(&udp_mutex);
        errno = EBADF;
        return -1;
    }

    switch(level) {
        case SOL_SOCKET:
            switch(option_name) {
                case SO_RCVTIMEO:
                case SO_SNDTIMEO:
                    if(!net_set_timeout(option_name == SO_RCVTIMEO ? &sock->opt.receive_ms :
                                        &sock->opt.send_ms, option_value, option_len))
                        goto ret_inval;
                    goto ret_success;
                case SO_REUSEADDR:
                case SO_BROADCAST:
                    if(option_len != sizeof(int))
                        goto ret_inval;
                    memcpy(&tmp, option_value, sizeof(int));
                    if(option_name == SO_REUSEADDR)
                        sock->opt.reuse = tmp != 0;
                    else
                        sock->opt.broadcast = tmp != 0;
                    goto ret_success;
                case SO_RCVBUF:
                    if(option_len != sizeof(tmp))
                        goto ret_inval;
                    memcpy(&tmp, option_value, sizeof(tmp));
                    if(tmp <= 0 || tmp > 128 * 1024)
                        goto ret_inval;
                    sock->limit = tmp;
                    goto ret_success;
                case SO_ACCEPTCONN:
                case SO_ERROR:
                case SO_TYPE:
                    goto ret_inval;
            }

            break;

        case IPPROTO_IP:
            if(sock->domain != AF_INET)
                goto ret_inval;

            switch(option_name) {
                case IP_ADD_MEMBERSHIP:
                case IP_DROP_MEMBERSHIP: {
                    int rv = udp_membership(sock, option_name, option_value, option_len);
                    mutex_unlock(&udp_mutex);
                    return rv;
                }
                case IP_MULTICAST_IF:
                    if(option_len != sizeof(tmp))
                        goto ret_inval;
                    memcpy(&tmp, option_value, sizeof(tmp));
                    if(!local_interface((uint32_t)tmp))
                        goto ret_inval;
                    goto ret_success;
                case IP_MULTICAST_TTL:
                case IP_MULTICAST_LOOP:
                    if(option_len == 1)
                        tmp = *(const uint8_t *)option_value;
                    else if(option_len == sizeof(tmp))
                        memcpy(&tmp, option_value, sizeof(tmp));
                    else
                        goto ret_inval;
                    if(option_name == IP_MULTICAST_TTL) {
                        if(tmp < -1 || tmp > 255)
                            goto ret_inval;
                        sock->group_hops = tmp < 0 ? 1 : tmp;
                    }
                    else
                        sock->group_loop = tmp != 0;
                    goto ret_success;
                case IP_TTL:
                    if(option_len != sizeof(int))
                        goto ret_inval;

                    tmp = *((int *)option_value);

                    if(tmp < -1 || tmp > 255)
                        goto ret_inval;
                    else if(tmp == -1)
                        sock->hop_limit = UDP_DEFAULT_HOPS;
                    else
                        sock->hop_limit = tmp;

                    goto ret_success;

                case IP_TOS:
                    if(option_len != sizeof(int))
                        goto ret_inval;

                    tmp = *((int *)option_value);

                    if(tmp < 0 || tmp > 255)
                        goto ret_inval;
                    else
                        sock->tos = tmp;

                    goto ret_success;
            }

            break;

        case IPPROTO_IPV6:
            if(sock->domain != AF_INET6)
                goto ret_inval;

            switch(option_name) {
                case IPV6_JOIN_GROUP:
                case IPV6_LEAVE_GROUP: {
                    int rv = udp_membership(sock, option_name, option_value, option_len);
                    mutex_unlock(&udp_mutex);
                    return rv;
                }
                case IPV6_MULTICAST_IF:
                    if(option_len != sizeof(tmp))
                        goto ret_inval;
                    memcpy(&tmp, option_value, sizeof(tmp));
                    if(tmp != 0)
                        goto ret_inval;
                    goto ret_success;
                case IPV6_MULTICAST_HOPS:
                case IPV6_MULTICAST_LOOP:
                    if(option_len == 1)
                        tmp = *(const uint8_t *)option_value;
                    else if(option_len == sizeof(tmp))
                        memcpy(&tmp, option_value, sizeof(tmp));
                    else
                        goto ret_inval;
                    if(option_name == IPV6_MULTICAST_HOPS) {
                        if(tmp < -1 || tmp > 255)
                            goto ret_inval;
                        sock->group_hops = tmp < 0 ? 1 : tmp;
                    }
                    else
                        sock->group_loop = tmp != 0;
                    goto ret_success;
                case IPV6_UNICAST_HOPS:
                    if(option_len != sizeof(int))
                        goto ret_inval;

                    tmp = *((int *)option_value);

                    if(tmp < -1 || tmp > 255)
                        goto ret_inval;
                    else if(tmp == -1)
                        sock->hop_limit = UDP_DEFAULT_HOPS;
                    else
                        sock->hop_limit = tmp;

                    goto ret_success;

                case IPV6_V6ONLY:
                    if(option_len != sizeof(int) || sock->local_addr.sin6_port)
                        goto ret_inval;

                    tmp = *((int *)option_value);

                    if(tmp)
                        sock->flags |= FS_SOCKET_V6ONLY;
                    else
                        sock->flags &= ~FS_SOCKET_V6ONLY;

                    goto ret_success;
            }

            break;

        case IPPROTO_UDP:
            if(sock->proto != IPPROTO_UDP)
                goto ret_inval;

            switch(option_name) {
                case UDP_NOCHECKSUM:
                    /* UDP/IPv6 packets must always have a checksum. */
                    if(sock->domain == AF_INET6)
                        goto ret_inval;

                    if(option_len != sizeof(int))
                        goto ret_inval;

                    tmp = *((int *)option_value);

                    if(tmp)
                        sock->int_flags |= UDPSOCK_NO_CHECKSUM;
                    else
                        sock->int_flags &= ~(UDPSOCK_NO_CHECKSUM);

                    goto ret_success;
            }

            break;

        case IPPROTO_UDPLITE:
            if(sock->proto != IPPROTO_UDPLITE)
                goto ret_inval;

            switch(option_name) {
                case UDPLITE_SEND_CSCOV:
                    if(option_len != sizeof(int))
                        goto ret_inval;

                    tmp = *((int *)option_value);

                    if(tmp && tmp < 8)
                        goto ret_inval;
                    else if(tmp > 0xFFFF)
                        tmp = 0xFFFF;

                    sock->udp_lite.send_cscov = (uint16_t)tmp;
                    goto ret_success;

                case UDPLITE_RECV_CSCOV:
                    if(option_len != sizeof(int))
                        goto ret_inval;

                    tmp = *((int *)option_value);

                    if(tmp && tmp < 8)
                        goto ret_inval;
                    else if(tmp > 0xFFFF)
                        tmp = 0xFFFF;

                    sock->udp_lite.recv_cscov = (uint16_t)tmp;
                    sock->int_flags |= UDPSOCK_LITE_RCVCOV;
                    goto ret_success;
            }

            break;
    }

    /* If it wasn't handled, return that error. */
    mutex_unlock(&udp_mutex);
    errno = ENOPROTOOPT;
    return -1;

ret_inval:
    mutex_unlock(&udp_mutex);
    errno = EINVAL;
    return -1;

ret_success:
    mutex_unlock(&udp_mutex);
    return 0;
}

static int net_udp_getsockname(net_socket_t *hnd, struct sockaddr *name,
                               socklen_t *name_len) {
    struct udp_sock *sock;
    struct sockaddr_in realaddr;
    struct sockaddr_in6 realaddr6;

    if(!name || !name_len) {
        errno = EFAULT;
        return -1;
    }

    if(mutex_lock_irqsafe(&udp_mutex))
        return -1;

    if(!(sock = (struct udp_sock *)hnd->data)) {
        mutex_unlock(&udp_mutex);
        errno = EBADF;
        return -1;
    }

    if(sock->domain == AF_INET) {
        memset(&realaddr, 0, sizeof(struct sockaddr_in));
        realaddr.sin_family = AF_INET;
        realaddr.sin_addr.s_addr =
            sock->local_addr.sin6_addr.__s6_addr.__s6_addr32[3];
        realaddr.sin_port = sock->local_addr.sin6_port;

        if(*name_len <= sizeof(struct sockaddr_in)) {
            /* Passed in a structure not big enough so truncate*/
            memcpy(name, &realaddr, *name_len);
        } else {
            memcpy(name, &realaddr, sizeof(struct sockaddr_in));
        }

        *name_len = sizeof(struct sockaddr_in);

        goto ret_success;

    } else if(sock->domain == AF_INET6) {
        memset(&realaddr6, 0, sizeof(struct sockaddr_in6));
        realaddr6.sin6_family = AF_INET6;
        realaddr6.sin6_addr = sock->local_addr.sin6_addr;
        realaddr6.sin6_port = sock->local_addr.sin6_port;

        if(*name_len <= sizeof(struct sockaddr_in6)) {
            /* Passed in a structure not big enough */
            memcpy(name, &realaddr6, *name_len);
        } else {
            memcpy(name, &realaddr6, sizeof(struct sockaddr_in6));
        }

        *name_len = sizeof(struct sockaddr_in6);

        goto ret_success;
    }

    mutex_unlock(&udp_mutex);
    errno = ENOTSOCK;
    return -1;

ret_success:
    mutex_unlock(&udp_mutex);
    return 0;
}

static int net_udp_getpeername(net_socket_t *hnd, struct sockaddr *name, socklen_t *name_len) {
    struct udp_sock *sock;
    struct sockaddr_in realaddr;
    struct sockaddr_in6 realaddr6;

    if(!name || !name_len) {
        errno = EFAULT;
        return -1;
    }

    if(mutex_lock_irqsafe(&udp_mutex)) {
        errno = EWOULDBLOCK;
        return -1;
    }

    if(!(sock = (struct udp_sock *)hnd->data)) {
        mutex_unlock(&udp_mutex);
        errno = EBADF;
        return -1;
    }

    /* If the socket is not connected, return an error */
    if(IN6_IS_ADDR_UNSPECIFIED(&sock->remote_addr.sin6_addr) || sock->remote_addr.sin6_port == 0) {
        mutex_unlock(&udp_mutex);
        errno = ENOTCONN;
        return -1;
    }

    /* Depending on the socket domain, return the appropriate address structure */
    if(sock->domain == AF_INET) {
        memset(&realaddr, 0, sizeof(struct sockaddr_in));
        realaddr.sin_family = AF_INET;
        realaddr.sin_addr.s_addr = sock->remote_addr.sin6_addr.__s6_addr.__s6_addr32[3];
        realaddr.sin_port = sock->remote_addr.sin6_port;

        if(*name_len <= sizeof(struct sockaddr_in)) {
            /* Passed in a structure not big enough so truncate*/
            memcpy(name, &realaddr, *name_len);
            errno = ENOBUFS;
        } else {
            memcpy(name, &realaddr, sizeof(struct sockaddr_in));
            *name_len = sizeof(struct sockaddr_in);
            goto ret_success;
        }
    } else if(sock->domain == AF_INET6) {
        memset(&realaddr6, 0, sizeof(struct sockaddr_in6));
        realaddr6.sin6_family = AF_INET6;
        realaddr6.sin6_addr = sock->remote_addr.sin6_addr;
        realaddr6.sin6_port = sock->remote_addr.sin6_port;

        if(*name_len <= sizeof(struct sockaddr_in6)) {
            /* Passed in a structure not big enough */
            memcpy(name, &realaddr6, *name_len);
            errno = ENOBUFS;
        } else {
            memcpy(name, &realaddr6, sizeof(struct sockaddr_in6));
            *name_len = sizeof(struct sockaddr_in6);
            goto ret_success;
        }
    }

    mutex_unlock(&udp_mutex);
    errno = ENOTSOCK;
    return -1;

ret_success:
    mutex_unlock(&udp_mutex);
    return 0;
}

static int net_udp_fcntl(net_socket_t *hnd, int cmd, va_list ap) {
    struct udp_sock *sock;
    long val;
    int rv = -1;

    if(mutex_lock_irqsafe(&udp_mutex))
        return -1;

    if(!(sock = (struct udp_sock *)hnd->data)) {
        mutex_unlock(&udp_mutex);
        errno = EBADF;
        return -1;
    }

    switch(cmd) {
        case F_SETFL:
            val = va_arg(ap, long);

            if(val & O_NONBLOCK)
                sock->flags |= FS_SOCKET_NONBLOCK;
            else
                sock->flags &= ~FS_SOCKET_NONBLOCK;

            rv = 0;
            goto out;

        case F_GETFL:
            rv = O_RDWR;

            if(sock->flags & FS_SOCKET_NONBLOCK)
                rv |= O_NONBLOCK;

            goto out;

        case F_GETFD:
        case F_SETFD:
            rv = 0;
            goto out;
    }

    errno = EINVAL;

out:
    mutex_unlock(&udp_mutex);
    return rv;
}

void net_udp_feedback(const struct net_feedback *msg) {
    if(mutex_lock_irqsafe(&udp_mutex))
        return;
    uintptr_t key = 0;
    struct udp_sock *s;
    LIST_FOREACH(s, &net_udp_sockets, sock_list) {
        if(s->proto != msg->protocol || s->local_addr.sin6_port != msg->sport ||
           !s->remote_addr.sin6_port || s->remote_addr.sin6_port != msg->dport ||
           memcmp(&s->remote_addr.sin6_addr, &msg->remote, 16))
            continue;
        if(!IN6_IS_ADDR_UNSPECIFIED(&s->local_addr.sin6_addr) &&
           memcmp(&s->local_addr.sin6_addr, &msg->local, 16))
            continue;
        if(msg->mtu) {
            uint64_t now = timer_ms_gettime64();
            if(now < s->mtu_expiry && msg->mtu >= s->path_mtu)
                break;
            s->path_mtu = msg->mtu;
            s->mtu_expiry = now + 600000;
        }
        s->opt.error = msg->error;
        key = s->poll_key;
        cond_broadcast(&s->ready);
        break;
    }
    mutex_unlock(&udp_mutex);
    if(key)
        __poll_socket_event(key, POLLERR);
}

static short net_udp_poll(net_socket_t *hnd, short events) {
    struct udp_sock *sock;
    short rv = POLLWRNORM;

    if(mutex_lock_irqsafe(&udp_mutex))
        return 0;

    if(!(sock = (struct udp_sock *)hnd->data)) {
        mutex_unlock(&udp_mutex);
        return POLLNVAL;
    }

    if(sock->opt.error)
        rv |= POLLERR;
    if(!TAILQ_EMPTY(&sock->packets) || (sock->flags & (SHUT_RD << 24)))
        rv |= POLLRDNORM;

    mutex_unlock(&udp_mutex);

    return rv & (events | POLLERR);
}

/* NetBSD 11 udp_input / udp6_input adapted for KOS. See NETBSD-LICENSES.
   IPv4 permits trailing padding. IPv6 requires exact lengths. UDP-Lite
   covers only a prefix but always uses the full pseudo-header length. */
static int net_udp_input(netif_t *src, int domain, const void *ip,
                         const uint8_t *data, size_t size) {
    struct sockaddr_in6 from = { .sin6_family = AF_INET6 };
    struct in6_addr dst;
    int proto;
    (void)src;

    if(size < sizeof(udp_hdr_t) || size > UINT16_MAX)
        goto bad_size;
    const udp_hdr_t *hdr = (const udp_hdr_t *)data;
    if(!hdr->dst_port)
        goto bad_size;
    if(domain == AF_INET) {
        const ip_hdr_t *v4 = ip;
        from.sin6_addr.__s6_addr.__s6_addr16[5] = 0xffff;
        dst = from.sin6_addr;
        from.sin6_addr.__s6_addr.__s6_addr32[3] = v4->src;
        dst.__s6_addr.__s6_addr32[3] = v4->dest;
        proto = v4->protocol;
    }
    else if(domain == AF_INET6) {
        const ipv6_hdr_t *v6 = ip;
        from.sin6_addr = v6->src_addr;
        dst = v6->dst_addr;
        if(IN6_IS_ADDR_V4MAPPED(&dst) || IN6_IS_ADDR_V4MAPPED(&from.sin6_addr))
            return -1;
        proto = v6->next_header;
    }
    else
        return -1;

    from.sin6_port = hdr->src_port;
    size_t covered = ntohs(hdr->length);
    if(proto == IPPROTO_UDPLITE && !covered)
        covered = size;
    if(covered < sizeof(*hdr) || covered > size)
        goto bad_size;
    if(proto == IPPROTO_UDP) {
        if(domain == AF_INET6 && covered != size)
            goto bad_size;
        size = covered;
    }
    if(hdr->checksum || domain == AF_INET6 || proto == IPPROTO_UDPLITE) {
        uint16_t sum = net_ipv6_checksum_pseudo(&from.sin6_addr, &dst, size, proto);
        if(!hdr->checksum || net_ipv4_checksum(data, covered, sum)) {
            ++udp_stats.pkt_recv_bad_chksum;
            return -1;
        }
    }

    if(mutex_lock_irqsafe(&udp_mutex))
        return -1;
    bool multicast = net_is_group(&dst);
    bool broadcast = domain == AF_INET && (dst.__s6_addr.__s6_addr32[3] == INADDR_BROADCAST ||
                     (src && src != &net_loop_if && !memcmp(dst.s6_addr + 12, src->broadcast, 4)));
    bool matched = false;
    uintptr_t keys[NET_GROUP_LIMIT];
    unsigned count = 0;
    struct udp_sock *sock;
    LIST_FOREACH(sock, &net_udp_sockets, sock_list) {
        if(sock->proto != proto || sock->local_addr.sin6_port != hdr->dst_port)
            continue;
        if(domain == AF_INET ? (sock->flags & FS_SOCKET_V6ONLY) : sock->domain == AF_INET)
            continue;
        if(multicast && group_index(sock, &dst) == sock->group_count)
            continue;
        if(!IN6_IS_ADDR_UNSPECIFIED(&sock->local_addr.sin6_addr) &&
           memcmp(&sock->local_addr.sin6_addr, &dst, sizeof(dst)))
            continue;
        if(sock->remote_addr.sin6_port &&
           (sock->remote_addr.sin6_port != from.sin6_port ||
            memcmp(&sock->remote_addr.sin6_addr, &from.sin6_addr, sizeof(dst))))
            continue;
        matched = true;
        if((sock->flags & (SHUT_RD << 24)) ||
           ((sock->int_flags & UDPSOCK_LITE_RCVCOV) && covered < size &&
            covered < sock->udp_lite.recv_cscov)) {
            continue;
        }

        /* Bound both bytes and records, including empty datagrams. */
        size_t len = size - sizeof(*hdr);
        struct udp_pkt *pkt;
        if(sock->records >= 256 || sock->bytes + len > sock->limit ||
           buffered + sizeof(*pkt) + len > 256 * 1024 ||
           !(pkt = malloc(sizeof(*pkt) + len))) {
            if(multicast || broadcast)
                continue;
            mutex_unlock(&udp_mutex);
            errno = ENOBUFS;
            return -1;
        }
        pkt->from = from;
        pkt->datasize = len;
        memcpy(pkt->data, data + sizeof(*hdr), len);
        TAILQ_INSERT_TAIL(&sock->packets, pkt, pkt_queue);
        sock->bytes += len;
        ++sock->records;
        buffered += sizeof(*pkt) + len;
        ++udp_stats.pkt_recv;
        cond_signal(&sock->ready);

        keys[count++] = sock->poll_key;
        if((!multicast && !broadcast) || count == NET_GROUP_LIMIT)
            break;
    }
    if(!matched && !multicast && !broadcast)
        ++udp_stats.pkt_recv_no_sock;
    mutex_unlock(&udp_mutex);
    for(unsigned i = 0; i < count; ++i)
        __poll_socket_event(keys[i], POLLRDNORM);
    return matched || multicast || broadcast ? 0 : NET_PORT_UNREACHABLE;

bad_size:
    ++udp_stats.pkt_recv_bad_size;
    return -1;
}

static int net_udp_send_raw(netif_t *net, const struct sockaddr_in6 *src,
                            const struct sockaddr_in6 *dst, const uint8_t *data,
                            size_t size, bool loop, int hops, int tos,
                            uint32_t iflags, int proto, uint16_t cscov, int blocking) {
    bool v4 = IN6_IS_ADDR_V4MAPPED(&dst->sin6_addr);
    if(size > UINT16_MAX - sizeof(udp_hdr_t) - (v4 ? sizeof(ip_hdr_t) : 0)) {
        errno = EMSGSIZE;
        ++udp_stats.pkt_send_failed;
        return -1;
    }
    uint16_t cs;
    int err;
    struct in6_addr srcaddr = src->sin6_addr;

    bool multicast = net_is_group(&dst->sin6_addr);
    if(net_loop_destination(&dst->sin6_addr) || (multicast && !net_default_dev))
        net = &net_loop_if;
    if(!net) {
        net = net_default_dev;

        if(!net) {
            errno = ENETDOWN;
            ++udp_stats.pkt_send_failed;
            return -1;
        }
    }

    if(IN6_IS_ADDR_UNSPECIFIED(&src->sin6_addr) || net_is_group(&src->sin6_addr)) {
        if(IN6_IS_ADDR_V4MAPPED(&dst->sin6_addr)) {
            srcaddr.__s6_addr.__s6_addr16[5] = 0xFFFF;
            srcaddr.__s6_addr.__s6_addr32[3] =
                htonl(net_ipv4_address(net->ip_addr));
        }
        else {
            if(net == &net_loop_if || IN6_IS_ADDR_LOOPBACK(&dst->sin6_addr)) {
                srcaddr = in6addr_loopback;
            }
            else if(IN6_IS_ADDR_LINKLOCAL(&dst->sin6_addr) ||
                    IN6_IS_ADDR_MC_LINKLOCAL(&dst->sin6_addr)) {
                srcaddr = net->ip6_lladdr;
            }
            else if(net->ip6_addr_count) {
                /* Punt and pick the first non-link-local address */
                srcaddr = net->ip6_addrs[0];
            }
            else {
                errno = ENETDOWN;
                ++udp_stats.pkt_send_failed;
                return -1;
            }
        }
    }

    /* Keep ordinary packets on the fast path. Large datagrams cannot
       consume a carrier's entire stack. */
    uint8_t local[1500];
    uint8_t *buf = size + sizeof(udp_hdr_t) <= sizeof(local) ?
                   local : malloc(size + sizeof(udp_hdr_t));
    if(!buf) {
        errno = ENOBUFS;
        ++udp_stats.pkt_send_failed;
        return -1;
    }
    udp_hdr_t *hdr = (udp_hdr_t *)buf;
    if(size)
        memcpy(buf + sizeof(*hdr), data, size);
    size += sizeof(*hdr);
    hdr->src_port = src->sin6_port;
    hdr->dst_port = dst->sin6_port;
    hdr->checksum = 0;
    if(proto == IPPROTO_UDP)
        cscov = size;
    else if(cscov > size)
        cscov = 0;
    hdr->length = htons(cscov);
    if(proto != IPPROTO_UDP || !v4 || !(iflags & UDPSOCK_NO_CHECKSUM)) {
        cs = net_ipv6_checksum_pseudo(&srcaddr, &dst->sin6_addr, size, proto);
        hdr->checksum = net_ipv4_checksum(buf, cscov ? cscov : size, cs);
        if(!hdr->checksum)
            hdr->checksum = 0xffff;
    }

    /* Pass everything off to the network layer to do the rest. */
    /* Admit the wire copy first. A retry must not duplicate local delivery. */
    bool wire = !multicast || (hops && net != &net_loop_if);
    err = wire ? net_ipv6_send_mode(net, buf, size, hops, tos, proto,
                                   &srcaddr, &dst->sin6_addr, blocking) : 0;
    if(!err && multicast && loop) {
        /* Use the bounded, deferred loopback queue. No socket locks held. */
        if(v4) {
            ip_hdr_t ip = { .version_ihl = 0x45, .protocol = proto,
                .ttl = hops, .length = htons(sizeof(ip) + size),
                .src = srcaddr.__s6_addr.__s6_addr32[3],
                .dest = dst->sin6_addr.__s6_addr.__s6_addr32[3] };
            ip.checksum = net_ipv4_checksum((const uint8_t *)&ip, sizeof(ip), 0);
            err = net_loop_send(&ip, sizeof(ip), buf, size);
        }
        else {
            ipv6_hdr_t ip = { .version_lclass = 0x60, .next_header = proto,
                .hop_limit = hops, .length = htons(size),
                .src_addr = srcaddr, .dst_addr = dst->sin6_addr };
            err = net_loop_send(&ip, sizeof(ip), buf, size);
        }
        if(wire)
            err = 0; /* The interface already accepted this datagram. */
    }
    if(buf != local)
        free(buf);

    if(err < 0) {
        ++udp_stats.pkt_send_failed;
        return -1;
    }
    else {
        ++udp_stats.pkt_sent;
        return size - sizeof(udp_hdr_t);
    }
}

net_udp_stats_t net_udp_get_stats(void) {
    return udp_stats;
}

/* Protocol handler for fs_socket. */
static fs_socket_proto_t proto = {
    FS_SOCKET_PROTO_ENTRY,
    PF_INET6,                           /* domain */
    SOCK_DGRAM,                         /* type */
    IPPROTO_UDP,                        /* protocol */
    net_udp_socket,
    net_udp_close,
    net_udp_accept,
    net_udp_bind,
    net_udp_connect,
    net_udp_listen,
    net_udp_recvfrom,
    net_udp_sendto,
    net_udp_shutdownsock,
    net_udp_input,
    net_udp_getsockopt,
    net_udp_setsockopt,
    net_udp_getsockname,
    net_udp_getpeername,
    net_udp_fcntl,
    net_udp_poll
};

static fs_socket_proto_t proto_lite = {
    FS_SOCKET_PROTO_ENTRY,
    PF_INET6,                           /* domain */
    SOCK_DGRAM,                         /* type */
    IPPROTO_UDPLITE,                    /* protocol */
    net_udp_socket,
    net_udp_close,
    net_udp_accept,
    net_udp_bind,
    net_udp_connect,
    net_udp_listen,
    net_udp_recvfrom,
    net_udp_sendto,
    net_udp_shutdownsock,
    net_udp_input,
    net_udp_getsockopt,
    net_udp_setsockopt,
    net_udp_getsockname,
    net_udp_getpeername,
    net_udp_fcntl,
    net_udp_poll
};

int net_udp_init(void) {
    return fs_socket_proto_add(&proto) | fs_socket_proto_add(&proto_lite);
}

void net_udp_shutdown(void) {
    fs_socket_proto_remove(&proto);
    fs_socket_proto_remove(&proto_lite);
}

#if __GNUC__ >= 9
#pragma GCC diagnostic pop
#endif

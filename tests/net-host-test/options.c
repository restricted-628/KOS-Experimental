/* SH-4 loopback regression tests for KOS socket options and half-close. */
#include <kos.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>
#include "net_core.h"
#include "net_shutdown_internal.h"

KOS_INIT_FLAGS(INIT_DEFAULT);
#define CHECK(x) do { if(!(x)) { printf("FAIL %d %s errno=%d\n", __LINE__, #x, errno); return -1; } } while(0)

static int option(int fd, int name, int expected) {
    int value = 12345;
    socklen_t len = sizeof(value);
    CHECK(!getsockopt(fd, SOL_SOCKET, name, &value, &len));
    CHECK(len == sizeof(value) && value == expected);
    return 0;
}

static int timeout(int fd, int name, int ms) {
    struct timeval tv = { .tv_sec = ms / 1000, .tv_usec = ms % 1000 * 1000 };
    CHECK(!setsockopt(fd, SOL_SOCKET, name, &tv, sizeof(tv)));
    struct timeval back = {0};
    socklen_t len = sizeof(back);
    CHECK(!getsockopt(fd, SOL_SOCKET, name, &back, &len));
    CHECK(len == sizeof(tv) && tv.tv_sec == back.tv_sec && tv.tv_usec == back.tv_usec);
    return 0;
}

static void *read_eof(void *arg) {
    char byte;
    return recv(*(int *)arg, &byte, 1, 0) == 0 ? arg : NULL;
}

/* Fill the peer window, then the local staging ring. Verify that a
   timed-out writer leaves both the stream and the accepted peer usable. */
static int pressure(struct sockaddr *addr, socklen_t len) {
    int server = socket(addr->sa_family, SOCK_STREAM, 0);
    int client = socket(addr->sa_family, SOCK_STREAM, 0);
    int one = 1, window = 256, capacity = 2048;
    CHECK(server >= 0 && client >= 0);
    CHECK(!setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)));
    CHECK(!bind(server, addr, len) && !listen(server, 1));
    CHECK(!setsockopt(server, SOL_SOCKET, SO_RCVBUF, &window, sizeof(window)));
    CHECK(!setsockopt(client, SOL_SOCKET, SO_SNDBUF, &capacity, sizeof(capacity)));
    CHECK(!fcntl(client, F_SETFL, O_NONBLOCK));
    CHECK(connect(client, addr, len) < 0 && errno == EINPROGRESS);
    int peer = accept(server, NULL, NULL);
    CHECK(peer >= 0 && !option(peer, SO_RCVBUF, window));
    struct pollfd p = { .fd = client, .events = POLLOUT };
    CHECK(poll(&p, 1, 1000) == 1 && (p.revents & POLLOUT));
    CHECK(!close(server));
    server = socket(addr->sa_family, SOCK_STREAM, 0);
    CHECK(server >= 0 && !setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)));
    CHECK(!bind(server, addr, len) && !listen(server, 1));
    CHECK(!fcntl(client, F_SETFL, 0) && !timeout(client, SO_SNDTIMEO, 100));
    CHECK(!timeout(peer, SO_RCVTIMEO, 1000));
    static char data[2048];
    CHECK(send(client, data, capacity, 0) == capacity);
    CHECK(send(client, data, window, 0) == window);
    CHECK(send(client, data, 1, 0) == -1 && errno == EWOULDBLOCK);
    for(int i = 0; i < 9; ++i)
        CHECK(recv(peer, data, window, MSG_WAITALL) == window);
    CHECK(send(client, "x", 1, 0) == 1);
    CHECK(recv(peer, data, 1, 0) == 1 && data[0] == 'x');
    kthread_t *first = thd_create(0, read_eof, &peer);
    kthread_t *second = thd_create(0, read_eof, &peer);
    CHECK(first && second);
    thd_sleep(25);
    CHECK(!shutdown(client, SHUT_WR));
    void *status;
    CHECK(!thd_join(first, &status) && status == &peer);
    CHECK(!thd_join(second, &status) && status == &peer);
    CHECK(!shutdown(peer, SHUT_WR));
    p.fd = peer;
    p.events = POLLIN;
    CHECK(poll(&p, 1, 1000) == 1 && (p.revents & POLLIN));
    CHECK(!close(peer) && !close(client) && !close(server));
    printf("PASS TCP backpressure and rebind domain %d\n", addr->sa_family);
    return 0;
}

static int check_tcp(struct sockaddr *addr, socklen_t len) {
    int server = socket(addr->sa_family, SOCK_STREAM, 0);
    int client = socket(addr->sa_family, SOCK_STREAM, 0), one = 1;
    CHECK(server >= 0 && client >= 0);
    int refused = socket(addr->sa_family, SOCK_STREAM, 0);
    CHECK(refused >= 0 && !fcntl(refused, F_SETFL, O_NONBLOCK));
    CHECK(connect(refused, addr, len) < 0 && errno == EINPROGRESS);
    struct pollfd err = { .fd = refused, .events = POLLOUT };
    CHECK(poll(&err, 1, 1000) == 1 && (err.revents & POLLERR));
    CHECK(!option(refused, SO_ERROR, ECONNREFUSED) && !option(refused, SO_ERROR, 0));
    CHECK(!close(refused));
    CHECK(!setsockopt(server, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one)));
    CHECK(!bind(server, addr, len) && !listen(server, 2));
    CHECK(!timeout(server, SO_RCVTIMEO, 30));
    CHECK(accept(server, NULL, NULL) < 0 && errno == EWOULDBLOCK);
    CHECK(!timeout(server, SO_RCVTIMEO, 1000));
    CHECK(!fcntl(client, F_SETFL, O_NONBLOCK));
    CHECK(connect(client, addr, len) < 0 && errno == EINPROGRESS);
    int peer = accept(server, NULL, NULL);
    CHECK(peer >= 0 && !option(peer, SO_KEEPALIVE, 1));
    struct pollfd p = { .fd = client, .events = POLLOUT };
    CHECK(poll(&p, 1, 1000) == 1 && (p.revents & POLLOUT));
    CHECK(!option(client, SO_ERROR, 0));
    CHECK(!fcntl(client, F_SETFL, 0));
    CHECK(!timeout(client, SO_RCVTIMEO, 30));
    char buf[4];
    CHECK(recv(client, buf, 1, 0) == -1 && errno == EWOULDBLOCK);
    CHECK(!timeout(client, SO_RCVTIMEO, 1000));
    CHECK(send(client, "req", 3, 0) == 3);
    CHECK(!shutdown(client, SHUT_WR) && !shutdown(client, SHUT_WR));
    CHECK(send(client, "x", 1, 0) < 0 && errno == EPIPE);
    CHECK(recv(peer, buf, 3, MSG_WAITALL) == 3 && !memcmp(buf, "req", 3));
    CHECK(recv(peer, buf, 1, 0) == 0);
    CHECK(send(peer, "y", 1, 0) == 1);
    CHECK(recv(client, buf, 1, 0) == 1 && buf[0] == 'y');
    CHECK(!close(peer) && !close(client));
    /* A listener without an acceptor leaves the SYN unanswered. */
    int stalled = socket(addr->sa_family, SOCK_STREAM, 0);
    CHECK(stalled >= 0 && !timeout(stalled, SO_SNDTIMEO, 100));
    CHECK(!fcntl(stalled, F_SETFL, O_NONBLOCK));
    CHECK(connect(stalled, addr, len) == -1 && errno == EINPROGRESS);
    p.fd = stalled;
    CHECK(poll(&p, 1, 1000) == 1 && (p.revents & POLLERR));
    CHECK(!option(stalled, SO_ERROR, ETIMEDOUT) && !option(stalled, SO_ERROR, 0));
    CHECK(!close(stalled) && !close(server));
    printf("PASS TCP half-close and timeout domain %d\n", addr->sa_family);
    return 0;
}

static int check_udp(struct sockaddr *addr, socklen_t len) {
    int fd = socket(addr->sa_family, SOCK_DGRAM, 0), one = 1;
    CHECK(fd >= 0);
    CHECK(setsockopt(fd, SOL_SOCKET, SO_ACCEPTCONN, &one, sizeof(one)) < 0 && errno == EINVAL);
    CHECK(!option(fd, SO_RCVBUF, 65536));
    CHECK(!timeout(fd, SO_RCVTIMEO, 30));
    char c;
    CHECK(recv(fd, &c, 1, 0) == -1 && errno == EWOULDBLOCK);
    CHECK(!connect(fd, addr, len) && send(fd, "x", 1, 0) == 1);
    struct pollfd p = { .fd = fd, .events = POLLIN };
    CHECK(poll(&p, 1, 1000) == 1 && (p.revents & POLLERR));
    CHECK(!option(fd, SO_ERROR, ECONNREFUSED) && !option(fd, SO_ERROR, 0));
    CHECK(!close(fd));
    printf("PASS UDP timeout and ICMP domain %d\n", addr->sa_family);
    return 0;
}

static int group(bool v6) {
    int family = v6 ? AF_INET6 : AF_INET;
    int level = v6 ? IPPROTO_IPV6 : IPPROTO_IP;
    int join = v6 ? IPV6_JOIN_GROUP : IP_ADD_MEMBERSHIP;
    int leave = v6 ? IPV6_LEAVE_GROUP : IP_DROP_MEMBERSHIP;
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(4510) };
    struct sockaddr_in6 b = { .sin6_family = AF_INET6, .sin6_port = htons(4511) };
    struct sockaddr *addr = v6 ? (struct sockaddr *)&b : (struct sockaddr *)&a;
    socklen_t len = v6 ? sizeof(b) : sizeof(a);
    struct ip_mreq r4 = { .imr_multiaddr.s_addr = htonl(0xef010203) };
    struct ipv6_mreq r6 = { .ipv6mr_multiaddr.s6_addr = {0xff, 2, [15] = 42} };
    const void *req = v6 ? (void *)&r6 : (void *)&r4;
    socklen_t size = v6 ? sizeof(r6) : sizeof(r4);
    int tx = socket(family, SOCK_DGRAM, 0), one = 1, zero = 0;
    struct pollfd rx[2];
    CHECK(tx >= 0);
    for(int i = 0; i < 2; ++i) {
        int fd = socket(family, SOCK_DGRAM, 0);
        CHECK(fd >= 0 && !setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)));
        CHECK(!bind(fd, addr, len));
        CHECK(!setsockopt(fd, level, join, req, size));
        CHECK(setsockopt(fd, level, join, req, size) == -1 && errno == EADDRINUSE);
        rx[i] = (struct pollfd){ .fd = fd, .events = POLLIN };
    }
    a.sin_addr = r4.imr_multiaddr;
    b.sin6_addr = r6.ipv6mr_multiaddr;
    CHECK(sendto(tx, "a", 1, 0, addr, len) == 1);
    char c;
    for(int i = 0; i < 2; ++i) {
        CHECK(poll(rx + i, 1, 1000) == 1);
        CHECK(recv(rx[i].fd, &c, 1, 0) == 1 && c == 'a');
    }
    CHECK(!setsockopt(rx[0].fd, level, leave, req, size));
    CHECK(sendto(tx, "b", 1, 0, addr, len) == 1);
    CHECK(poll(rx, 2, 1000) == 1 && !rx[0].revents);
    CHECK(recv(rx[1].fd, &c, 1, 0) == 1 && c == 'b');
    CHECK(!setsockopt(tx, level, v6 ? IPV6_MULTICAST_LOOP : IP_MULTICAST_LOOP, &zero, sizeof(zero)));
    CHECK(sendto(tx, "c", 1, 0, addr, len) == 1 && !poll(rx, 2, 50));
    CHECK(!close(rx[0].fd) && !close(rx[1].fd) && !close(tx));
    printf("PASS membership domain %d\n", family);
    return 0;
}

int main(void) {
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(3950),
                             .sin_addr.s_addr = htonl(0x7f000001) };
    struct sockaddr_in6 b = { .sin6_family = AF_INET6, .sin6_port = htons(3951),
                              .sin6_addr = IN6ADDR_LOOPBACK_INIT };
    CHECK(!net_init_loopback());
    CHECK(!check_udp((struct sockaddr *)&a, sizeof(a)));
    CHECK(!check_udp((struct sockaddr *)&b, sizeof(b)));
    CHECK(!group(false) && !group(true));
    CHECK(!check_tcp((struct sockaddr *)&a, sizeof(a)));
    CHECK(!check_tcp((struct sockaddr *)&b, sizeof(b)));
    a.sin_port = b.sin6_port = htons(3955);
    CHECK(!pressure((struct sockaddr *)&a, sizeof(a)));
    b.sin6_port = htons(3956);
    CHECK(!pressure((struct sockaddr *)&b, sizeof(b)));
    CHECK(!net_shutdown_checked());
    puts("PASS net features");
    return 0;
}

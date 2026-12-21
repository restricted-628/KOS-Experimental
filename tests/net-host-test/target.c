/* Exercise real KOS sockets on SH-4 without a physical network interface. */
#include <kos.h>
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <netinet/udplite.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "net_ipv4.h"
#include "net_core.h"
#include "net_tcp_flow.h"
#include "net_shutdown_internal.h"

KOS_INIT_FLAGS(INIT_DEFAULT);

#define CHECK(x) do { if(!(x)) { printf("FAIL %d %s errno=%d\n", __LINE__, #x, errno); return -1; } } while(0)
static uint8_t payload[8192], result[8192];

static int recovery(void) {
    struct tcp_flow f;
    flow_init(&f, 1000);
    flow_sample(&f, 500, 10);
    flow_sample(&f, 1500, 20);
    CHECK(f.sample_end == 500 && f.sample_time == 10);
    CHECK(!flow_ack(&f, 1000, 1000, 500, 110) && f.timeout == 300);
    flow_sample(&f, 2500, 120);
    CHECK(!flow_ack(&f, 1000, 2000, 2500, 320) && f.srtt8 == 900);
    flow_sample(&f, 3500, 330);
    flow_loss(&f, 1000, UINT32_MAX - 3999, 2000, false);
    CHECK(!f.sampling && f.window == 6000);
    CHECK(flow_ack(&f, 1000, 2000, UINT32_MAX - 1999, 340) && f.window == 5000);
    CHECK(!flow_ack(&f, 1000, 4000, 2000, 350) && f.window == 3000);
    flow_loss(&f, 1000, 2000, 6000, true);
    CHECK(f.window == 1000 && f.retry == 2000);
    CHECK(!flow_ack(&f, 1000, 2000, 4000, 360) && f.retry == 4000);
    CHECK(!flow_ack(&f, 1000, 2000, 6000, 370) && f.recovery == FLOW_NORMAL);
    puts("PASS RTT and TCP loss recovery");
    return 0;
}

static int checksums(void) {
    for(unsigned off = 0; off < 4; ++off) {
        uint32_t sum = 0x9a52;
        for(unsigned size = 0; size < 4100; ++size) {
            uint16_t want = ~(sum + (sum >> 16));
            CHECK(net_ipv4_checksum(payload + off, size, 0x9a52) == want);
            sum += (uint32_t)payload[off + size] << (8 * (size & 1));
            sum = (sum & 65535) + (sum >> 16);
        }
    }
    puts("PASS checksum");
    return 0;
}

static int datagrams(struct sockaddr *addr, socklen_t len, int protocol) {
    int rx = socket(addr->sa_family, SOCK_DGRAM, protocol);
    int tx = socket(addr->sa_family, SOCK_DGRAM, protocol);
    CHECK(rx >= 0 && tx >= 0);
    CHECK(!bind(rx, addr, len));
    CHECK(!connect(tx, addr, len));
    CHECK(recv(rx, result, 1, MSG_DONTWAIT) < 0 && errno == EWOULDBLOCK);
    if(protocol == IPPROTO_UDPLITE) {
        int coverage = 11;
        CHECK(!setsockopt(tx, protocol, UDPLITE_SEND_CSCOV, &coverage, sizeof(coverage)));
        CHECK(!setsockopt(rx, protocol, UDPLITE_RECV_CSCOV, &coverage, sizeof(coverage)));
    }
    const unsigned sizes[] = {0, 1, 3, 128, 1460, 4097};
    for(unsigned i = 0; i < sizeof(sizes) / sizeof(*sizes); ++i) {
        int n = sizes[i];
        CHECK(send(tx, payload + 1, n, 0) == n);
        struct pollfd pfd = { .fd = rx, .events = POLLIN };
        CHECK(poll(&pfd, 1, 900) == 1);
        CHECK(recv(rx, result, sizeof(result), MSG_PEEK) == n);
        struct sockaddr_in6 peer;
        socklen_t plen = sizeof(peer);
        CHECK(recvfrom(rx, result, sizeof(result), 0, (struct sockaddr *)&peer, &plen) == n);
        CHECK(!memcmp(result, payload + 1, n) && plen == len);
        CHECK(sendto(rx, result, n, 0, (struct sockaddr *)&peer, plen) == n);
        CHECK(recv(tx, result, sizeof(result), 0) == n);
        CHECK(!memcmp(result, payload + 1, n));
    }
    CHECK(!close(tx) && !close(rx));
    printf("PASS datagrams domain %d protocol %d\n", addr->sa_family, protocol);
    return 0;
}

static void *reader(void *arg) {
    uint8_t b;
    return recv(*(int *)arg, &b, 1, 0) == 0 ? arg : NULL;
}

static void *wait_readable(void *arg) {
    int *fds = arg;
    struct pollfd p[] = {
        { .fd = fds[0], .events = POLLIN },
        { .fd = fds[1], .events = POLLIN },
    };
    return poll(p, 2, 900) == 1 && (p[0].revents & POLLIN) && !p[1].revents ? arg : NULL;
}

static int limits(struct sockaddr *addr, socklen_t len) {
    int rx = socket(addr->sa_family, SOCK_DGRAM, 0);
    int tx = socket(addr->sa_family, SOCK_DGRAM, 0);
    int limit = 3;
    CHECK(rx >= 0 && tx >= 0);
    CHECK(!bind(rx, addr, len) && !connect(tx, addr, len));
    CHECK(!setsockopt(rx, SOL_SOCKET, SO_RCVBUF, &limit, sizeof(limit)));
    /* A dropped datagram must not consume the next one's budget. */
    CHECK(send(tx, "drop", 4, 0) == 4);
    CHECK(send(tx, "one", 3, 0) == 3);
    CHECK(recv(rx, result, sizeof(result), 0) == 3 && !memcmp(result, "one", 3));
    CHECK(send(tx, "two", 3, 0) == 3);
    CHECK(recv(rx, result, 1, 0) == 1 && result[0] == 't');
    CHECK(recv(rx, result, 1, MSG_DONTWAIT) < 0 && errno == EWOULDBLOCK);
    int alias = dup(rx);
    CHECK(alias >= 0 && !close(rx));
    int reused = socket(addr->sa_family, SOCK_DGRAM, 0);
    CHECK(reused == rx);
    int pair[] = {alias, reused};
    kthread_t *poller = thd_create(0, wait_readable, pair);
    CHECK(poller);
    thd_sleep(25);
    /* A stale notification must not make the new socket readable. */
    __poll_socket_event((uintptr_t)fs_get_handle(reused), POLLRDNORM);
    thd_sleep(25);
    CHECK(send(tx, "dup", 3, 0) == 3);
    void *ready;
    CHECK(!thd_join(poller, &ready) && ready == pair);
    CHECK(!close(reused));
    CHECK(recv(alias, result, 3, 0) == 3 && !memcmp(result, "dup", 3));
    kthread_t *t = thd_create(0, reader, &alias);
    CHECK(t);
    thd_sleep(25);
    CHECK(!shutdown(alias, SHUT_RD));
    void *ret;
    CHECK(!thd_join(t, &ret) && ret == &alias);
    CHECK(!close(alias) && !close(tx));
    puts("PASS receive limits, dup and shutdown wakeup");
    return 0;
}

static void *echo(void *arg) {
    int fd = accept(*(int *)arg, NULL, NULL);
    if(fd < 0)
        return NULL;
    for(size_t done = 0; done < sizeof(payload); ) {
        uint8_t chunk[512];
        ssize_t n = recv(fd, chunk, sizeof(chunk), 0);
        if(n <= 0 || send(fd, chunk, n, 0) != n)
            return NULL;
        done += n;
    }
    close(fd);
    return arg;
}

static int stream(struct sockaddr *addr, socklen_t len) {
    int server = socket(addr->sa_family, SOCK_STREAM, IPPROTO_TCP);
    int client = socket(addr->sa_family, SOCK_STREAM, IPPROTO_TCP);
    CHECK(server >= 0 && client >= 0);
    CHECK(!bind(server, addr, len));
    CHECK(!listen(server, 2));
    kthread_t *thread = thd_create(0, echo, &server);
    CHECK(thread);
    CHECK(!connect(client, addr, len));
    CHECK(send(client, payload, sizeof(payload), 0) == sizeof(payload));
    for(size_t done = 0; done < sizeof(result); ) {
        ssize_t n = recv(client, result + done, sizeof(result) - done, 0);
        CHECK(n > 0);
        done += n;
    }
    CHECK(!memcmp(result, payload, sizeof(result)));
    void *status;
    CHECK(!thd_join(thread, &status) && status == &server);
    CHECK(!close(server) && !close(client));
    printf("PASS TCP domain %d\n", addr->sa_family);
    return 0;
}

int main(void) {
    struct sockaddr_in v4 = { .sin_family = AF_INET, .sin_port = htons(3891),
                              .sin_addr.s_addr = htonl(0x7f000001) };
    struct sockaddr_in6 v6 = { .sin6_family = AF_INET6, .sin6_port = htons(3892),
                               .sin6_addr = IN6ADDR_LOOPBACK_INIT };
    for(unsigned i = 0; i < sizeof(payload); ++i)
        payload[i] = i * 73 + (i >> 4);
    CHECK(!checksums());
    CHECK(!recovery());
    CHECK(!net_init_loopback());
    CHECK(!net_default_dev);
    CHECK(net_init(0) < 0 && errno == EBUSY);
    CHECK(!datagrams((struct sockaddr *)&v4, sizeof(v4), IPPROTO_UDP));
    CHECK(!datagrams((struct sockaddr *)&v6, sizeof(v6), IPPROTO_UDP));
    CHECK(!datagrams((struct sockaddr *)&v4, sizeof(v4), IPPROTO_UDPLITE));
    CHECK(!datagrams((struct sockaddr *)&v6, sizeof(v6), IPPROTO_UDPLITE));
    CHECK(!limits((struct sockaddr *)&v4, sizeof(v4)));
    CHECK(!stream((struct sockaddr *)&v4, sizeof(v4)));
    CHECK(!stream((struct sockaddr *)&v6, sizeof(v6)));
    CHECK(!net_shutdown_checked());
    puts("PASS host stack");
    return 0;
}

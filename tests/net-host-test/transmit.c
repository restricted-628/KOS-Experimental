/* Exercise KOS datagram admission on SH-4 with a synthetic network interface. */
#include <kos.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include "net_shutdown_internal.h"

KOS_INIT_FLAGS(INIT_DEFAULT);

#define CHECK(x) do { if(!(x)) { printf("FAIL %d errno=%d\n", __LINE__, errno); return -1; } } while(0)

static int expected, seen, wrong, reject, status;
static uint8_t payload[3100];

static int tx(netif_t *n, const uint8_t *data, int len, int blocking) {
    if(len <= 0 || !data || len > n->mtu + 14 || blocking != expected)
        ++wrong;
    return ++seen == reject ? status : NETIF_TX_OK;
}

static int detect(netif_t *n) { (void)n; return 0; }
static int up(netif_t *n) { n->flags |= NETIF_RUNNING | NETIF_INITIALIZED; return 0; }
static int down(netif_t *n) { n->flags &= ~(NETIF_RUNNING | NETIF_INITIALIZED); return 0; }
static int mc(netif_t *n, const uint8_t *a, int k) { (void)n; (void)a; (void)k; return 0; }

static netif_t device = {
    .name = "tx", .mtu = 1500, .ip_addr = {192, 0, 2, 1}, .netmask = {255, 255, 255, 0},
    .mac_addr = {2, 1, 2, 3, 4, 5},
    .ip6_lladdr = { .s6_addr = {0xfe, 0x80, [15] = 1} },
    .if_detect = detect, .if_init = up, .if_start = up, .if_stop = down,
    .if_shutdown = down, .if_set_mc = mc, .if_tx = tx
};

static int exercise(struct sockaddr *dst, socklen_t len) {
    int fd = socket(dst->sa_family, SOCK_DGRAM, IPPROTO_UDP);
    CHECK(fd >= 0);
    seen = wrong = 0;
    expected = NETIF_NOBLOCK;
    status = NETIF_TX_AGAIN;
    if(!(device.flags & NETIF_NOETH)) {
        /* Rejected ARP/NDP must not leave an accepted payload behind. */
        reject = 1;
        CHECK(sendto(fd, payload, 64, MSG_DONTWAIT, dst, len) < 0 && errno == EAGAIN);
        CHECK(sendto(fd, payload, 64, MSG_DONTWAIT, dst, len) == 64);
        CHECK(seen == 2);
        CHECK(sendto(fd, payload, 64, MSG_DONTWAIT, dst, len) < 0 && errno == EAGAIN);
        uint8_t mac[6] = {2, 2, 3, 4, 5, 6};
        if(dst->sa_family == AF_INET) {
            uint8_t ip[4] = {192, 0, 2, 2};
            CHECK(!net_arp_insert(&device, mac, ip, 0));
        }
        else
            CHECK(!net_ndp_insert(&device, mac, &((struct sockaddr_in6 *)dst)->sin6_addr, 0));
        CHECK(seen == 3 && !wrong);
    }

    expected = NETIF_BLOCK;
    reject = 0;
    CHECK(sendto(fd, payload, 64, 0, dst, len) == 64 && !wrong);
    expected = NETIF_NOBLOCK;
    reject = seen + 1;
    CHECK(sendto(fd, payload, 64, MSG_DONTWAIT, dst, len) < 0 && errno == EAGAIN);
    CHECK(!fcntl(fd, F_SETFL, O_NONBLOCK));
    CHECK(!connect(fd, dst, len));
    reject = seen + 1;
    CHECK(send(fd, payload, 64, 0) < 0 && errno == EAGAIN);
    status = NETIF_TX_ERROR;
    reject = seen + 1;
    CHECK(send(fd, payload, 64, 0) < 0 && errno == ENETDOWN);
    int first = seen;
    CHECK(send(fd, payload, sizeof(payload), 0) == sizeof(payload));
    CHECK(seen == first + 3 && !wrong);
    CHECK(!close(fd));
    return 0;
}

int main(void) {
    struct sockaddr_in v4 = { .sin_family = AF_INET, .sin_port = htons(30246),
        .sin_addr.s_addr = htonl(0xc0000202) };
    struct sockaddr_in6 v6 = { .sin6_family = AF_INET6, .sin6_port = htons(30246),
        .sin6_addr = { .s6_addr = {0xfe, 0x80, [15] = 2} } };
    CHECK(!net_reg_device(&device) && !net_init(0) && net_default_dev == &device);
    for(int i = 0; i < 2; ++i) {
        CHECK(!exercise((struct sockaddr *)&v4, sizeof(v4)));
        CHECK(!exercise((struct sockaddr *)&v6, sizeof(v6)));
        device.flags |= NETIF_NOETH;
    }
    CHECK(!net_shutdown_checked());
    puts("RESULT: PASS (UDP transmit policy)");
    return 0;
}

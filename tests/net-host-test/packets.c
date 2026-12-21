/* Feed local IP packets through the actual transport dispatchers. */
#include <kos.h>
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "net_core.h"
#include "net_ipv4.h"
#include "net_ipv6.h"
#include "net_shutdown_internal.h"

KOS_INIT_FLAGS(INIT_DEFAULT);
#define CHECK(x) do { if(!(x)) { printf("FAIL %d %s errno=%d\n", __LINE__, #x, errno); return -1; } } while(0)

static int extensions(void) {
    struct sockaddr_in6 dst = { .sin6_family = AF_INET6, .sin6_port = htons(4512),
                                .sin6_addr = IN6ADDR_LOOPBACK_INIT };
    int fd = socket(AF_INET6, SOCK_DGRAM, 0);
    CHECK(fd >= 0 && !bind(fd, (struct sockaddr *)&dst, sizeof(dst)));
    struct {
        ipv6_hdr_t ip;
        uint8_t hop[8], routing[8], frag[8], dest[8];
        uint16_t udp[8];
    } pkt = {
        .ip = { .version_lclass = 0x60, .length = htons(48),
                .src_addr = IN6ADDR_LOOPBACK_INIT, .dst_addr = IN6ADDR_LOOPBACK_INIT },
        .hop = {43}, .routing = {44}, .frag = {60}, .dest = {17},
        .udp = {htons(1234), htons(4512), htons(16), 0, 1, 2, 3, 4}
    };
    uint16_t sum = net_ipv6_checksum_pseudo(&dst.sin6_addr, &dst.sin6_addr, 16, IPPROTO_UDP);
    pkt.udp[3] = net_ipv4_checksum((uint8_t *)pkt.udp, 16, sum);
    uint8_t data[8];
    const uint8_t *bytes = (const uint8_t *)&pkt;
    CHECK(!net_ipv6_input(&net_loop_if, bytes, sizeof(pkt), NULL));
    CHECK(recv(fd, data, 8, MSG_DONTWAIT) == 8 && !memcmp(data, pkt.udp + 4, 8));
    pkt.dest[0] = 44;
    CHECK(net_ipv6_input(&net_loop_if, bytes, sizeof(pkt), NULL) < 0);
    pkt.dest[0] = 17;
    pkt.routing[3] = 1;
    CHECK(net_ipv6_input(&net_loop_if, bytes, sizeof(pkt), NULL) < 0);
    pkt.routing[3] = 0;
    pkt.hop[1] = 20;
    CHECK(net_ipv6_input(&net_loop_if, bytes, sizeof(pkt), NULL) < 0);
    pkt.hop[1] = 0;
    pkt.hop[2] = 0x40;
    CHECK(net_ipv6_input(&net_loop_if, bytes, sizeof(pkt), NULL) < 0);
    CHECK(recv(fd, data, 8, MSG_DONTWAIT) < 0 && errno == EWOULDBLOCK);
    CHECK(!close(fd));
    puts("PASS IPv6 extension chain and atomic fragment");
    return 0;
}

static int mtu(bool v6) {
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(4513),
                             .sin_addr.s_addr = htonl(0x7f000001) };
    struct sockaddr_in6 b = { .sin6_family = AF_INET6, .sin6_port = htons(4514),
                              .sin6_addr = IN6ADDR_LOOPBACK_INIT };
    struct sockaddr *addr = v6 ? (struct sockaddr *)&b : (struct sockaddr *)&a;
    socklen_t len = v6 ? sizeof(b) : sizeof(a);
    int fd = socket(addr->sa_family, SOCK_DGRAM, 0);
    CHECK(fd >= 0 && !bind(fd, addr, len) && !connect(fd, addr, len));
    struct in6_addr target = IN6ADDR_LOOPBACK_INIT;
    uint8_t quote[56] = {0};
    uint16_t udp[4] = {htons(4513), htons(4513), htons(1408), 0};
    if(v6) {
        ipv6_hdr_t ip = { .version_lclass = 0x60, .length = htons(1408),
                          .src_addr = target, .dst_addr = target, .next_header = IPPROTO_UDP };
        quote[0] = 2;
        quote[6] = 5; /* 1280 bytes */
        memcpy(quote + 8, &ip, sizeof(ip));
        udp[0] = udp[1] = htons(4514);
    }
    else {
        ip_hdr_t ip = { .version_ihl = 0x45, .protocol = IPPROTO_UDP, .length = htons(1428),
                        .src = a.sin_addr.s_addr, .dest = a.sin_addr.s_addr };
        ip.checksum = net_ipv4_checksum((const uint8_t *)&ip, sizeof(ip), 0);
        quote[0] = 3;
        quote[1] = 4;
        quote[6] = 4; /* 1024 bytes */
        target.s6_addr[10] = target.s6_addr[11] = 255;
        target.s6_addr[12] = 127;
        memcpy(quote + 8, &ip, sizeof(ip));
    }
    size_t n = v6 ? 56 : 36;
    memcpy(quote + n - 8, udp, sizeof(udp));
    struct pollfd p = { .fd = fd, .events = POLLIN };
    net_icmp_feedback(quote, n - 1, &target, v6);
    quote[n - 5] ^= 1;
    net_icmp_feedback(quote, n, &target, v6);
    CHECK(!poll(&p, 1, 0));
    quote[n - 5] ^= 1;
    net_icmp_feedback(quote, n, &target, v6);
    CHECK(poll(&p, 1, 0) == 1 && (p.revents & POLLERR));
    int error = 0;
    socklen_t size = sizeof(error);
    CHECK(!getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) && error == EMSGSIZE);
    static char data[1400];
    CHECK(send(fd, data, sizeof(data), 0) == -1 && errno == EMSGSIZE);
    CHECK(send(fd, data, 1, 0) == 1);
    CHECK(!close(fd));
    printf("PASS IPv%d UDP path MTU\n", v6 ? 6 : 4);
    return 0;
}

int main(void) {
    CHECK(!net_init_loopback());
    CHECK(!extensions());
    CHECK(!mtu(false) && !mtu(true));
    CHECK(!net_shutdown_checked());
    puts("PASS net features");
    return 0;
}

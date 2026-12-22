/* Dreamcast target test. Simulate only the Ethernet peer. Exercise the real
   receive hook, PPP worker, negotiation, default route and BSD sockets. */
#include <kos.h>
#include <ppp/ppp.h>
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <unistd.h>

KOS_INIT_FLAGS(INIT_DEFAULT);

#define CHECK(x) do { if(!(x)) { printf("FAIL line %d errno=%d\n", __LINE__, errno); return 1; } } while(0)

static const uint8_t peer[] = {2,0,0,0,0,2};
static const uint8_t tags[] = {1,4,0,2,0x7d,0x7e, 1,16,0,1,3};
static _Alignas(32) uint8_t reply[1514];
static int quiet, bad, padt, auth, packets, busy;
static int chap, responses, v6, collisions;
static const uint8_t challenge[] = {1,19,0,21,16,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};

static void inject(netif_t *eth, unsigned size) {
    reply[18] = size >> 8;
    reply[19] = size;
    net_input(eth, reply, size + 20);
}

static int tx(netif_t *eth, const uint8_t *p, int n, int blocking) {
    if(n < 20 || p[12] != 0x88 || (p[13] != 0x63 && p[13] != 0x64))
        return NETIF_TX_OK;
    if(blocking || n > 1514 || p[14] != 0x11 || n != 20 + 256 * p[18] + p[19])
        return bad = 1;
    if(quiet == 1 || quiet == 3) {
        if(quiet == 3)
            pppoe_cancel();
        return NETIF_TX_OK;
    }
    memcpy(reply, p, n);
    memcpy(reply, eth->mac_addr, 6);
    memcpy(reply + 6, peer, 6);
    if(p[13] == 0x63) {
        if(p[15] == 9 && n == 36 && !memcmp(p + 24, "test", 4)) {
            reply[15] = 7;
            memcpy(reply + n, (uint8_t[]){1,2,0,2,'a','c'}, 6);
            memcpy(reply + n + 6, tags, sizeof(tags));
            reply[32] ^= 1; /* A different Host-Uniq must be ignored. */
            reply[11]++;
            inject(eth, 22 + sizeof(tags));
            reply[11]--;
            reply[32] ^= 1;
            inject(eth, 22 + sizeof(tags));
        }
        else if(p[15] == 0x19 && n == 36 + sizeof(tags) &&
                !memcmp(p, peer, 6) && !memcmp(p + 36, tags, sizeof(tags))) {
            reply[15] = 0x65;
            reply[16] = 0x12;
            reply[17] = 0x34;
            inject(eth, 16);
        }
        else if(p[15] == 0xa7 && p[16] == 0x12 && p[17] == 0x34)
            ++padt;
        else
            bad = 2;
        return NETIF_TX_OK;
    }
    if(quiet == 2 || quiet == 4) {
        if(quiet == 4)
            pppoe_cancel();
        return NETIF_TX_OK;
    }
    if(p[15] || p[16] != 0x12 || p[17] != 0x34 || n < 26 || memcmp(p, peer, 6))
        return bad = 3;

    unsigned proto = p[20] * 256 + p[21];
    if(proto == 0x21) {
        if(n != 1514 || p[31] != IPPROTO_UDP)
            return bad = 4;
        if(!busy++)
            return NETIF_TX_AGAIN;
        ++packets;
        memcpy(reply + 34, p + 38, 4);
        memcpy(reply + 38, p + 34, 4);
        inject(eth, 1494);
    }
    else if(p[22] == 1 && proto == 0xc021) {
        bool mru = false;
        for(int i = 26; i < n;) {
            if(i + 2 > n || p[i+1] < 2 || i + p[i+1] > n)
                return bad = 5;
            if(p[i] == 1 && p[i+1] == 4 && p[i+2] == 5 && p[i+3] == 0xd4)
                mru = true;
            else if(p[i] != 5)
                return bad = 6;
            i += p[i+1];
        }
        if(!mru)
            return bad = 7;
        reply[22] = 2;
        inject(eth, n - 20);
        if(chap) {
            memcpy(reply + 22, (uint8_t[]){1,77,0,9,3,5,0xc2,0x23,5}, 9);
            inject(eth, 11);
        }
        else {
            memcpy(reply + 22, (uint8_t[]){1,77,0,8,3,4,0xc0,0x23}, 8);
            inject(eth, 10);
        }
    }
    else if(chap && p[22] == 2 && proto == 0xc021) {
        reply[21] = 0x23;
        reply[20] = 0xc2;
        memcpy(reply + 22, challenge, sizeof(challenge));
        inject(eth, sizeof(challenge) + 2);
    }
    else if(chap && proto == 0xc223) {
        /* Independently computed for ID 19, secret "p" and bytes 0..15. */
        const uint8_t expected[] = {0x31,0x3b,0xf8,0x20,0xec,0xdc,0x66,0x6a,
                                     0xf4,0xa4,0x71,0xe4,0x6e,0x63,0x12,0x2e};
        if(n != 44 || p[22] != 2 || p[23] != 19 || p[26] != 16 ||
           memcmp(p + 27, expected, 16) || p[43] != 'u')
            return bad = 10;
        ++responses;
        memcpy(reply + 22, (uint8_t[]){4,18,0,4}, 4);
        inject(eth, 6); /* stale failure */
        reply[22] = chap == 2 ? 4 : 3;
        reply[23] = 19;
        inject(eth, 6);
    }
    else if(proto == 0x8057 && p[22] == 1) {
        if(n != 36 || p[26] != 1 || p[27] != 10)
            return bad = 11;
        if(chap == 3) {
            reply[22] = 4;
            inject(eth, 16);
        }
        else if(p[35] == 1) {
            reply[22] = 3;
            reply[35] = 2;
            inject(eth, 16);
        }
        else {
            if(p[35] != 2)
                return bad = 12;
            reply[22] = 2;
            inject(eth, 16);
            reply[22] = 1;
            reply[23] = 82;
            inject(eth, 16); /* collides with our own identifier */
        }
    }
    else if(proto == 0x8057 && p[22] == 3) {
        if(n != 36 || !p[35] || p[35] == 2)
            return bad = 13;
        ++collisions;
        reply[22] = 1;
        reply[23] = 83;
        reply[35] = 1;
        inject(eth, 16);
    }
    else if(proto == 0x57 && p[28] == 58) {
        if(n != 70 || p[62] != 133)
            return bad = 15; /* Router solicitation without Ethernet options. */
        /* A checksummed advertisement for 2001:db8::/64 from fe80::1. */
        static const uint8_t advertisement[] = {
            0x60,0x00,0x00,0x00,0x00,0x30,0x3a,0xff,0xfe,0x80,0x00,0x00,
            0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x01,
            0xfe,0x80,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
            0x00,0x00,0x00,0x02,0x86,0x00,0xaf,0x72,0x40,0x00,0x07,0x08,
            0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x03,0x04,0x40,0x40,
            0x00,0x00,0x0e,0x10,0x00,0x00,0x07,0x08,0x00,0x00,0x00,0x00,
            0x20,0x01,0x0d,0xb8,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
            0x00,0x00,0x00,0x00,
        };
        memcpy(reply + 22, advertisement, sizeof(advertisement));
        inject(eth, 2 + sizeof(advertisement));
    }
    else if(proto == 0x57) {
        if(n != 1514 || p[28] != IPPROTO_UDP || p[30] != 0xfe || p[31] != 0x80 ||
           p[45] != 2 || p[61] != 1)
            return bad = 14;
        ++v6;
        memcpy(reply + 30, p + 46, 16);
        memcpy(reply + 46, p + 30, 16);
        inject(eth, 1494);
    }
    else if(p[22] == 1 && proto == 0xc023) {
        if(n != 30 || memcmp(p + 26, "\1u\1p", 4))
            return bad = 8;
        ++auth;
        memcpy(reply + 22, (uint8_t[]){2,p[23],0,5,0}, 5);
        inject(eth, 7);
    }
    else if(p[22] == 1 && proto == 0x8021) {
        if(n != 38)
            return bad = 9;
        if(!p[28]) {
            reply[22] = 3;
            memcpy(reply + 28, (uint8_t[]){10,0,0,2}, 4);
            memcpy(reply + 34, (uint8_t[]){10,0,0,1}, 4);
            inject(eth, 18);
        }
        else {
            reply[22] = 2;
            inject(eth, 18);
            memcpy(reply + 22, (uint8_t[]){1,78,0,10,3,6,10,0,0,1}, 10);
            inject(eth, 12);
        }
    }
    return NETIF_TX_OK;
}

static int probe(netif_t *n) { (void)n; return 0; }
static int up(netif_t *n) { n->flags |= NETIF_RUNNING | NETIF_INITIALIZED; return 0; }
static int down(netif_t *n) { n->flags &= ~(NETIF_RUNNING | NETIF_INITIALIZED); return 0; }
static int mc(netif_t *n, const uint8_t *d, int c) { (void)n; (void)d; (void)c; return 0; }
static netif_t mock = {
    .name = "test", .mtu = 1500, .mac_addr = {2,0,0,0,0,1},
    .if_detect = probe, .if_init = up, .if_start = up, .if_stop = down,
    .if_shutdown = down, .if_set_mc = mc, .if_tx = tx
};

static int start(void) {
    CHECK(!ppp_init());
    CHECK(!pppoe_init(&mock, "test", quiet ? 250 : 2000));
    CHECK(!ppp_set_login("u", "p"));
    return 0;
}

static int test_ipv6(uint32_t networks) {
    CHECK(!start());
    CHECK(ppp_set_networks(PPP_NETWORK_IPV6, 0) < 0);
    CHECK(!ppp_set_networks(networks, 1));
    ppp_set_flags(ppp_get_flags() | PPP_FLAG_AUTH_CHAP);
    CHECK(!ppp_connect_timed(4000));
    CHECK(!bad && ppp_get_networks() == networks);
    CHECK(ppp_get_peer_flags() & PPP_FLAG_AUTH_CHAP);
    CHECK(net_default_dev->ip6_lladdr.s6_addr[15] == 2);
    CHECK(net_default_dev->ip6_gateway.s6_addr[15] == 1);
    CHECK(net_default_dev->mtu6 == 1492);
    CHECK(!net_icmp6_send_rsol(net_default_dev));
    for(unsigned i = 0; i < 100 && !net_default_dev->ip6_addr_count; ++i)
        thd_sleep(5);
    CHECK(net_default_dev->ip6_addr_count == 1);
    CHECK(!memcmp(net_default_dev->ip6_addrs[0].s6_addr, (uint8_t[]){0x20,1,0x0d,0xb8}, 4));
    CHECK(net_default_dev->ip6_addrs[0].s6_addr[15] == 2);
    CHECK((net_default_dev->ip_addr[0] != 0) == !!(networks & PPP_NETWORK_IPV4));
    struct sockaddr_in6 to = { .sin6_family = AF_INET6, .sin6_port = htons(2301) };
    int s = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    CHECK(s >= 0 && !bind(s, (struct sockaddr *)&to, sizeof(to)));
    to.sin6_addr = net_default_dev->ip6_gateway;
    static uint8_t data[1444], echo[1444];
    for(size_t i = 0; i < sizeof(data); ++i)
        data[i] = i;
    CHECK(sendto(s, data, sizeof(data), MSG_DONTWAIT, (struct sockaddr *)&to,
                 sizeof(to)) == sizeof(data));
    struct pollfd fd = { .fd = s, .events = POLLIN };
    CHECK(poll(&fd, 1, 2000) == 1);
    CHECK(recv(s, echo, sizeof(echo), MSG_DONTWAIT) == sizeof(echo));
    CHECK(!memcmp(data, echo, sizeof(data)));
    close(s);
    CHECK(!ppp_shutdown() && !ppp_get_networks() && net_default_dev == &mock);
    return 0;
}

int main(void) {
    CHECK(!net_reg_device(&mock));
    CHECK(!net_init_no_dhcp());
    CHECK(net_default_dev == &mock);
    CHECK(!start());
    int rc = ppp_connect_timed(4000);
    printf("PPPoE connect %d peer error %d\n", rc, bad);
    CHECK(!rc && !bad && auth == 1);
    CHECK(net_default_dev != &mock && net_default_dev->mtu == 1492);
    CHECK(!memcmp(net_default_dev->ip_addr, (uint8_t[]){10,0,0,2}, 4));
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(2300) };
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    CHECK(s >= 0 && !bind(s, (struct sockaddr *)&to, sizeof(to)));
    to.sin_addr.s_addr = htonl(0x0a000001);
    static uint8_t data[1464], echo[1464];
    for(size_t i = 0; i < sizeof(data); ++i)
        data[i] = i;
    CHECK(sendto(s, data, sizeof(data), MSG_DONTWAIT, (struct sockaddr *)&to,
                 sizeof(to)) == sizeof(data));
    struct pollfd fd = { .fd = s, .events = POLLIN };
    CHECK(poll(&fd, 1, 2000) == 1);
    CHECK(recv(s, echo, sizeof(echo), MSG_DONTWAIT) == sizeof(echo));
    CHECK(!memcmp(data, echo, sizeof(data)) && packets == 1 && !bad);
    close(s);
    reply[13] = 0x63;
    reply[15] = 0xa7;
    reply[17] = 0x35;
    inject(&mock, 0);
    thd_sleep(30);
    CHECK(net_default_dev != &mock);
    reply[17] = 0x34;
    inject(&mock, 0);
    for(int i = 0; i < 100 && net_default_dev != &mock; ++i)
        thd_sleep(5);
    CHECK(net_default_dev == &mock);
    CHECK(!ppp_shutdown() && !padt);
    CHECK(!start() && !ppp_connect_timed(4000));
    CHECK(!ppp_shutdown() && padt == 1 && net_default_dev == &mock);
    for(quiet = 1; quiet <= 2; ++quiet) {
        CHECK(!start());
        CHECK(ppp_connect_timed(250) < 0 && errno == ETIMEDOUT);
        CHECK(!ppp_shutdown() && net_default_dev == &mock);
    }
    for(quiet = 3; quiet <= 4; ++quiet) {
        CHECK(!start());
        CHECK(ppp_connect_timed(500) < 0 && errno == ECANCELED);
        CHECK(!ppp_shutdown() && net_default_dev == &mock);
    }
    CHECK(!bad && padt == 3);
    quiet = 0;
    chap = 1;
    CHECK(!test_ipv6(PPP_NETWORK_IPV4 | PPP_NETWORK_IPV6));
    CHECK(!test_ipv6(PPP_NETWORK_IPV6));
    CHECK(v6 == 2 && responses == 2 && collisions == 2);
    chap = 2;
    CHECK(!start() && ppp_connect_timed(1000) < 0 && errno == ENETDOWN);
    CHECK(!ppp_shutdown() && net_default_dev == &mock && responses == 3);
    chap = 3;
    CHECK(!start() && !ppp_set_networks(PPP_NETWORK_IPV6, 1));
    CHECK(ppp_connect_timed(1000) < 0 && errno == ENETDOWN);
    CHECK(!ppp_shutdown() && net_default_dev == &mock);
    chap = 0;
    CHECK(!start());
    ppp_set_flags(ppp_get_flags() | PPP_FLAG_AUTH_CHAP);
    CHECK(ppp_connect_timed(300) < 0 && auth == 2); /* no PAP fallback */
    CHECK(!ppp_shutdown() && net_default_dev == &mock);
    CHECK(!start() && !ppp_connect_timed(4000));
    net_shutdown();
    CHECK(!net_default_dev && padt == 9 && !bad);
    printf("RESULT: PASS (PPPoE discovery, PAP, CHAP, IPCP, IPv6CP, UDP, PADT, timeouts, cancel, shutdown)\n");
    return 0;
}

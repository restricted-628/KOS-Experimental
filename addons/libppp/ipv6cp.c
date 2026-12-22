/* KallistiOS ##version##
   IPv6 over PPP (RFC 5072)
   Copyright (C) 2026 Joseph Black
*/
#include <string.h>
#include <kos/timer.h>
#include "ppp_internal.h"
#include "net_ipv6.h"

enum { IFID = 1, IFID_LEN = 10, REQUEST_LEN = 14 };
static struct {
    ppp_state_t *st;
    uint8_t id, local[8], peer[8];
    bool local_ack, peer_ack;
    unsigned attempts;
    uint64_t retry;
} cp;

static int send_request(void) {
    if(++cp.attempts > 10)
        return _ppp_enter_phase(PPP_PHASE_DEAD);
    uint8_t msg[REQUEST_LEN] = {LCP_CONFIGURE_REQUEST, ++cp.id, 0, REQUEST_LEN, IFID, IFID_LEN};
    memcpy(msg + 6, cp.local, 8);
    cp.local_ack = false;
    cp.retry = timer_ms_gettime64() + 3000;
    return ppp_send(msg, sizeof(msg), PPP_PROTOCOL_IPV6CP);
}

static void phase_changed(ppp_protocol_t *self, int old, int phase) {
    (void)self;
    (void)old;
    cp.retry = 0;
    if(phase != PPP_PHASE_NETWORK || !(cp.st->networks & PPP_NETWORK_IPV6))
        return;
    if(cp.st->netif->mtu < 1280) {
        _ppp_enter_phase(PPP_PHASE_DEAD);
        return;
    }
    cp.attempts = 0;
    cp.peer_ack = false;
    for(unsigned i = 0; i < 8; ++i)
        cp.local[i] = cp.st->iid >> (56 - i * 8);
    send_request();
}

static void timeout(ppp_protocol_t *self, uint64_t now) {
    (void)self;
    if(cp.retry && now >= cp.retry)
        send_request();
}

static void check_open(void) {
    if(!cp.local_ack || !cp.peer_ack)
        return;
    netif_t *n = cp.st->netif;
    n->ip6_lladdr = (struct in6_addr){ .s6_addr = {0xfe, 0x80} };
    memcpy(n->ip6_lladdr.s6_addr + 8, cp.local, 8);
    n->ip6_gateway = (struct in6_addr){ .s6_addr = {0xfe, 0x80} };
    memcpy(n->ip6_gateway.s6_addr + 8, cp.peer, 8);
    n->mtu6 = n->mtu;
    cp.retry = 0;
    _ppp_network_up(PPP_NETWORK_IPV6);
}

static bool zero_id(const uint8_t *p) {
    return !memcmp(p, (uint8_t[8]){0}, 8);
}

static int peer_request(const uint8_t *p, size_t len) {
    uint8_t response[1500] = {LCP_CONFIGURE_REJECT, p[1]};
    const uint8_t *id = NULL;
    size_t used = 4;
    for(size_t i = 4; i < len;) {
        if(len - i < 2 || p[i+1] < 2 || p[i+1] > len - i)
            return -1;
        unsigned n = p[i+1];
        if(p[i] == IFID && n == IFID_LEN && !id)
            id = p + i + 2;
        else {
            memcpy(response + used, p + i, n);
            used += n;
        }
        i += n;
    }
    if(cp.st->opened & PPP_NETWORK_IPV6) {
        cp.st->opened &= ~PPP_NETWORK_IPV6;
        cp.attempts = 0;
        send_request();
    }
    cp.peer_ack = false;
    if(used == 4) {
        used = REQUEST_LEN;
        response[4] = IFID;
        response[5] = IFID_LEN;
        if(!id || zero_id(id) || !memcmp(id, cp.local, 8)) {
            response[0] = LCP_CONFIGURE_NAK;
            response[13] = cp.local[7] == 1 ? 2 : 1;
        }
        else {
            response[0] = LCP_CONFIGURE_ACK;
            memcpy(response + 6, id, 8);
        }
    }
    response[2] = used >> 8;
    response[3] = used;
    if(ppp_send(response, used, PPP_PROTOCOL_IPV6CP) < 0)
        return -1;
    if(response[0] == LCP_CONFIGURE_ACK) {
        memcpy(cp.peer, id, 8);
        cp.peer_ack = true;
        check_open();
    }
    return 0;
}

static int control(ppp_protocol_t *self, const uint8_t *p, size_t len) {
    (void)self;
    if(cp.st->phase != PPP_PHASE_NETWORK)
        return 0;
    if(p[0] == LCP_CONFIGURE_REQUEST)
        return peer_request(p, len);
    if(p[0] == LCP_TERMINATE_REQUEST) {
        uint8_t ack[] = {LCP_TERMINATE_ACK, p[1], 0, 4};
        ppp_send(ack, sizeof(ack), PPP_PROTOCOL_IPV6CP);
        return _ppp_enter_phase(PPP_PHASE_DEAD);
    }
    if(p[0] == LCP_CODE_REJECT)
        return _ppp_enter_phase(PPP_PHASE_DEAD);
    if(p[0] == LCP_TERMINATE_ACK)
        return 0;
    if(p[0] < LCP_CONFIGURE_REQUEST || p[0] > LCP_CODE_REJECT) {
        uint8_t reject[1500];
        unsigned n = len + 4;
        if(n > cp.st->peer_mru)
            n = cp.st->peer_mru;
        reject[0] = LCP_CODE_REJECT;
        reject[1] = p[1];
        reject[2] = n >> 8;
        reject[3] = n;
        memcpy(reject + 4, p, n - 4);
        return ppp_send(reject, n, PPP_PROTOCOL_IPV6CP);
    }
    if(p[1] != cp.id || cp.local_ack || len != REQUEST_LEN ||
       p[4] != IFID || p[5] != IFID_LEN)
        return 0;
    if(p[0] == LCP_CONFIGURE_NAK) {
        if(zero_id(p + 6) || (cp.peer_ack && !memcmp(p + 6, cp.peer, 8)))
            return -1;
        memcpy(cp.local, p + 6, 8);
        return send_request();
    }
    if(memcmp(p + 6, cp.local, 8))
        return -1;
    if(p[0] == LCP_CONFIGURE_REJECT)
        return _ppp_enter_phase(PPP_PHASE_DEAD);
    if(p[0] == LCP_CONFIGURE_ACK) {
        cp.local_ack = true;
        check_open();
    }
    return 0;
}

static int ipv6_input(ppp_protocol_t *self, const uint8_t *p, size_t len) {
    (void)self;
    if(cp.st->opened & PPP_NETWORK_IPV6)
        return net_ipv6_input(cp.st->netif, p, len, NULL);
    return 0;
}

int _ppp_ipv6cp_init(ppp_state_t *st) {
    static ppp_protocol_t control_proto = {
        .name = "ipv6cp", .code = PPP_PROTOCOL_IPV6CP, .input = control,
        .enter_phase = phase_changed, .check_timeouts = timeout, .shutdown = ppp_del_protocol
    };
    static ppp_protocol_t ip = {
        .name = "ipv6", .code = PPP_PROTOCOL_IPv6, .input = ipv6_input,
        .shutdown = ppp_del_protocol
    };
    memset(&cp, 0, sizeof(cp));
    cp.st = st;
    return ppp_add_protocol(&control_proto) | ppp_add_protocol(&ip);
}

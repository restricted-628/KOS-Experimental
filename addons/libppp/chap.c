/* KallistiOS ##version##
   RFC 1994 CHAP-MD5 peer for libppp.
   Copyright (C) 2026 Joseph Black
*/
#include <string.h>
#include <kos/md5.h>
#include <kos/timer.h>
#include "ppp_internal.h"

static ppp_state_t *link_state;
static uint64_t deadline;
static uint8_t pending_id;
static bool pending;

static void chap_phase(ppp_protocol_t *self, int old, int phase) {
    (void)self;
    (void)old;
    pending = false;
    deadline = 0;
    if(phase == PPP_PHASE_AUTHENTICATE && link_state->auth_proto == PPP_PROTOCOL_CHAP) {
        if(!link_state->username || !link_state->passwd)
            _ppp_enter_phase(PPP_PHASE_DEAD);
        else
            deadline = timer_ms_gettime64() + 30000;
    }
}

static int chap_input(ppp_protocol_t *self, const uint8_t *p, size_t len) {
    (void)self;
    ppp_state_t *st = link_state;
    if(st->auth_proto != PPP_PROTOCOL_CHAP ||
       (st->phase != PPP_PHASE_AUTHENTICATE && st->phase != PPP_PHASE_NETWORK))
        return 0;

    /* A peer can challenge us again after the network layer has opened. */
    if(p[0] == 1) {
        if(len < 5 || !p[4] || p[4] > len - 5)
            return -1;
        size_t name_len = strlen(st->username);
        size_t n = 21 + name_len;
        if(n > st->peer_mru)
            return _ppp_enter_phase(PPP_PHASE_DEAD);
        uint8_t response[21 + 255] = {2, p[1], n >> 8, n, 16};
        kos_md5_cxt_t ctx;
        kos_md5_start(&ctx);
        kos_md5_hash_block(&ctx, p + 1, 1);
        kos_md5_hash_block(&ctx, (const uint8_t *)st->passwd, strlen(st->passwd));
        kos_md5_hash_block(&ctx, p + 5, p[4]);
        kos_md5_finish(&ctx, response + 5);
        memcpy(response + 21, st->username, name_len);
        if(!deadline)
            deadline = timer_ms_gettime64() + 30000;
        pending_id = p[1];
        pending = ppp_send(response, n, PPP_PROTOCOL_CHAP) == 0;
        return pending ? 0 : -1;
    }
    if(!pending || p[1] != pending_id || (p[0] != 3 && p[0] != 4))
        return 0;
    pending = false;
    deadline = 0;
    if(p[0] == 4)
        return _ppp_enter_phase(PPP_PHASE_DEAD);
    if(st->phase == PPP_PHASE_AUTHENTICATE)
        return _ppp_enter_phase(PPP_PHASE_NETWORK);
    return 0;
}

static void chap_timeout(ppp_protocol_t *self, uint64_t now) {
    (void)self;
    if(deadline && now >= deadline)
        _ppp_enter_phase(PPP_PHASE_DEAD);
}

int _ppp_chap_init(ppp_state_t *state) {
    static ppp_protocol_t proto = {
        .name = "chap", .code = PPP_PROTOCOL_CHAP, .input = chap_input,
        .shutdown = ppp_del_protocol, .enter_phase = chap_phase,
        .check_timeouts = chap_timeout
    };
    link_state = state;
    return ppp_add_protocol(&proto);
}

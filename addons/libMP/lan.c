/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black */
#include "lan_internal.h"
#include <arpa/inet.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* MP, version, type, game, sender, recipient, tick. All words big endian.
   Lockstep carries two ticks. Predictive play has a distinct version
   per window, including discovery, so mismatched peers never pair. */
enum { HELLO = 1, OFFER, INPUT, HEADER = 20, MAX_PACKET = HEADER + HISTORY * PAIR,
       RETRY_MS = 40, TIMEOUT_MS = 5000 };

static size_t packet_size(const mp_lan_t *lan) {
    return HEADER + 2 * PAIR * (lan->history ? lan->history->window : 1);
}

static uint8_t version(const mp_lan_t *lan) {
    return lan->history ? 0x10 + lan->history->window : 1;
}

void mp_lan_close(mp_lan_t *lan) {
    if(lan) {
        close(lan->fd);
        free(lan);
    }
}

static mp_lan_t *open_lan(bool host, const char *ip, uint16_t port,
                          uint32_t game, uint32_t nonce) {
    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = htons(port) };
    if(!port || !game || !nonce || (ip && inet_pton(AF_INET, ip, &addr.sin_addr) != 1)) {
        errno = EINVAL;
        return NULL;
    }
    mp_lan_t *lan = calloc(1, sizeof(*lan));
    if(!lan)
        return NULL;
    lan->host = host;
    lan->game = game;
    lan->nonce = nonce;
    lan->fd = socket(AF_INET, SOCK_DGRAM, 0);
    if(lan->fd < 0) {
        free(lan);
        return NULL;
    }
    int yes = 1;
    if((host && bind(lan->fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) ||
       (!host && !ip && setsockopt(lan->fd, SOL_SOCKET, SO_BROADCAST,
                                    &yes, sizeof(yes)) < 0)) {
        int error = errno;
        mp_lan_close(lan);
        errno = error;
        return NULL;
    }
    if(!host && !ip)
        addr.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    lan->peer = addr;
    return lan;
}

mp_lan_t *mp_lan_host(uint16_t port, uint32_t game, uint32_t nonce) {
    return open_lan(true, NULL, port, game, nonce);
}

mp_lan_t *mp_lan_join(const char *host, uint16_t port, uint32_t game, uint32_t nonce) {
    return open_lan(false, host, port, game, nonce);
}

int mp_send_packet(mp_lan_t *lan, const struct sockaddr_in *to, uint32_t dest,
                   uint8_t *buf, size_t size) {
    buf[0] = 'M';
    buf[1] = 'P';
    buf[2] = version(lan);
    put32(buf + 4, lan->game);
    put32(buf + 8, lan->nonce);
    put32(buf + 12, dest);
    ssize_t n = sendto(lan->fd, buf, size, MSG_DONTWAIT,
                       (const struct sockaddr *)to, sizeof(*to));
    if(n == (ssize_t)size)
        return 1;
    if(n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK ||
                 errno == EINTR || errno == ENOBUFS))
        return 0;
    if(n >= 0)
        errno = EIO;
    return -1;
}

static int transmit(mp_lan_t *lan, const struct sockaddr_in *to, uint32_t dest,
                    uint8_t kind) {
    uint8_t buf[MAX_PACKET];
    size_t size = packet_size(lan);
    buf[3] = kind;
    if(kind != INPUT)
        memset(buf + 16, 0, size - 16);
    else if(lan->sync.data && !lan->history) {
        /* A peer may still be waiting for our final lockstep input. */
        put32(buf + 16, lan->frame.tick);
        memcpy(buf + HEADER, lan->previous, PAIR);
        memset(buf + HEADER + PAIR, 0, PAIR);
    }
    else if(lan->history) {
        put32(buf + 16, lan->history->tick);
        memcpy(buf + HEADER, lan->history->local, size - HEADER);
    }
    else {
        put32(buf + 16, lan->frame.tick + 1);
        mp_pack_pair(buf + HEADER, lan->own);
        memcpy(buf + HEADER + PAIR, lan->previous, PAIR);
    }
    return mp_send_packet(lan, to, dest, buf, size);
}

int mp_lan_send(mp_lan_t *lan, uint64_t now) {
    if((lan->host && !lan->remote) || now < lan->retry)
        return 0;
    int result = transmit(lan, &lan->peer, lan->remote, lan->remote ? INPUT : HELLO);
    lan->retry = now + (lan->remote ? RETRY_MS : 250);
    return result;
}

static bool accept_history(mp_history_t *h, const uint8_t *buf) {
    uint32_t tick = get32(buf + 16);
    if(tick <= h->known || (tick > h->tick && tick - h->tick > h->window) ||
       tick - h->known > 2 * h->window)
        return false;
    for(unsigned i = 0; i < tick - h->known; ++i) {
        const uint8_t *data = buf + HEADER + i * PAIR;
        for(unsigned j = 0; j < 2; ++j, data += PAD) {
            static const uint8_t neutral[PAD - 1] = {0};
            if(data[0] > 2 || (data[0] != 2 && memcmp(data + 1, neutral, PAD - 1)))
                return false;
        }
    }
    unsigned count = tick - h->known;
    if(count < 2 * h->window)
        memmove(h->remote + count, h->remote, (2 * h->window - count) * PAIR);
    memcpy(h->remote, buf + HEADER, count * PAIR);
    h->known = tick;
    return true;
}

int mp_lan_receive(mp_lan_t *lan) {
    for(unsigned i = 0; i < 8 && !lan->received; ++i) {
        uint8_t buf[MAX_PACKET + 1]; /* Reject oversized datagrams too. */
        struct sockaddr_in from;
        socklen_t length = sizeof(from);
        ssize_t n = recvfrom(lan->fd, buf, sizeof(buf), MSG_DONTWAIT,
                             (struct sockaddr *)&from, &length);
        if(n < 0)
            return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? 0 : -1;
        if(n < HEADER || n > MAX_PACKET || length != sizeof(from) ||
           from.sin_family != AF_INET ||
           memcmp(buf, "MP", 2) || buf[2] != version(lan) || get32(buf + 4) != lan->game)
            continue;
        uint32_t sender = get32(buf + 8), dest = get32(buf + 12);
        if(!sender)
            continue;
        if(lan->remote || !lan->host) {
            if(lan->peer.sin_port != from.sin_port ||
               (lan->peer.sin_addr.s_addr != htonl(INADDR_BROADCAST) &&
                lan->peer.sin_addr.s_addr != from.sin_addr.s_addr) ||
               (lan->remote && lan->remote != sender))
                continue;
        }
        if(buf[3] > INPUT) {
            if(lan->control && lan->remote && dest == lan->nonce &&
               lan->control(lan, buf, (size_t)n) < 0)
                return -1;
            continue;
        }
        if(lan->sync.data || n != (ssize_t)packet_size(lan))
            continue;
        /* The host reserves nothing until the guest echoes its nonce. */
        if(!lan->remote && lan->host && buf[3] == HELLO && !dest) {
            if(transmit(lan, &from, sender, OFFER) < 0)
                return -1;
            continue;
        }
        if(dest != lan->nonce)
            continue;
        if(!lan->remote && !lan->host) {
            if(buf[3] == OFFER) {
                lan->remote = sender;
                lan->peer = from;
                lan->retry = 0;
            }
            continue;
        }
        if(buf[3] != INPUT)
            continue;
        if(lan->history) {
            if(accept_history(lan->history, buf)) {
                lan->peer = from;
                lan->remote = sender;
            }
            continue;
        }
        uint32_t ahead = get32(buf + 16) - (lan->frame.tick + 1);
        if(ahead > 1 || (ahead && !lan->remote))
            continue;
        const uint8_t *data = buf + HEADER + PAIR * ahead;
        if(data[0] > 2 || data[PAD] > 2)
            continue;
        if(ahead && buf[HEADER] <= 2 && buf[HEADER + PAD] <= 2) {
            memcpy(lan->next, buf + HEADER, PAIR);
            lan->buffered = true;
        }
        lan->peer = from;
        lan->remote = sender;
        memcpy(lan->incoming, data, PAIR);
        lan->received = true;
    }
    return 0;
}

int mp_lan_step(mp_lan_t *lan, const mp_session_t *local, uint64_t now,
                mp_frame_t *out) {
    if(!lan || lan->history || !local || !local->limit || local->limit > 2 || !out ||
       out == &local->frame) {
        errno = EINVAL;
        return -1;
    }
    if(lan->sync.data) {
        errno = EBUSY;
        return -1;
    }
    if(lan->error) {
        errno = lan->error;
        return -1;
    }
    if(!lan->frozen) {
        memcpy(lan->own, local->frame.players, sizeof(lan->own));
        lan->frozen = true;
        lan->since = now;
        lan->retry = 0;
    }
    if(now - lan->since >= (lan->remote ? TIMEOUT_MS : 30000)) {
        errno = lan->error = ETIMEDOUT;
        return -1;
    }
    bool searching = !lan->remote;
    if(mp_lan_receive(lan) < 0) {
        lan->error = errno;
        return -1;
    }
    if(searching && lan->remote)
        lan->since = now;
    int result = mp_lan_send(lan, now);
    if(result < 0) {
        lan->error = errno;
        return -1;
    }
    if(result && lan->remote)
        lan->sent = true;
    if(!lan->received || !lan->sent)
        return 0;

    for(unsigned i = 0; i < MP_PLAYERS; ++i) {
        mp_player_t *p = &lan->frame.players[i];
        uint32_t old = p->pad.buttons;
        *p = (i < 2) == lan->host ? lan->own[i % 2] : mp_unpack_player(lan->incoming + PAD * (i % 2));
        p->pressed = p->pad.buttons & ~old;
        p->released = old & ~p->pad.buttons;
    }
    ++lan->frame.tick;
    *out = lan->frame;
    mp_pack_pair(lan->previous, lan->own);
    lan->frozen = lan->sent = false;
    lan->received = lan->buffered;
    if(lan->buffered) {
        memcpy(lan->incoming, lan->next, PAIR);
        lan->buffered = false;
    }
    return 1;
}

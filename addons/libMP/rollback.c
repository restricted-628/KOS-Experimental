/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black */
#include "lan_internal.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

struct mp_rollback {
    mp_lan_t *lan;
    mp_rollback_config_t game;
    mp_history_t inputs;
    uint32_t confirmed, corrections;
    bool started;
    /* One extra frame preserves button history before the oldest guess. */
    mp_frame_t frames[MP_ROLLBACK_MAX + 1];
    uint8_t snapshots[];
};

mp_rollback_t *mp_rollback_open(mp_lan_t *lan, const mp_rollback_config_t *game) {
    if(!lan || !game || !game->state || !game->state_bytes || !game->simulate ||
       !game->window || game->window > MP_ROLLBACK_MAX) {
        errno = EINVAL;
        return NULL;
    }
    if(lan->frozen || lan->remote || lan->history || lan->error) {
        errno = EBUSY;
        return NULL;
    }
    if(game->state_bytes > (SIZE_MAX - sizeof(mp_rollback_t)) / game->window) {
        errno = EOVERFLOW;
        return NULL;
    }
    mp_rollback_t *m = calloc(1, sizeof(*m) + game->window * game->state_bytes);
    if(m) {
        m->game = *game;
        m->lan = lan;
        m->inputs.window = game->window;
        lan->history = &m->inputs;
        for(unsigned i = 0; i < MP_PLAYERS; ++i)
            m->frames[0].players[i].port = MP_NO_PORT;
    }
    return m;
}

void mp_rollback_close(mp_rollback_t *m) {
    if(m) {
        mp_lan_close(m->lan);
        free(m);
    }
}

mp_rollback_stats_t mp_rollback_stats(const mp_rollback_t *m) {
    return (mp_rollback_stats_t){ m->inputs.tick, m->confirmed, m->corrections };
}

static mp_frame_t *frame(mp_rollback_t *m, uint32_t tick) {
    return &m->frames[tick % (m->inputs.window + 1)];
}

static uint8_t *snapshot(mp_rollback_t *m, uint32_t tick) {
    return m->snapshots + (tick % m->inputs.window) * m->game.state_bytes;
}

/* Retain original local inputs on replay. The last known remote state is
   the prediction for every later tick, including disconnects. */
static void simulate(mp_rollback_t *m, uint32_t tick) {
    mp_history_t *h = &m->inputs;
    mp_frame_t *f = frame(m, tick);
    const mp_frame_t *prev = frame(m, tick - 1);
    unsigned remote = m->lan->host ? 2 : 0;
    f->tick = tick;
    for(unsigned i = 0; i < 2; ++i) {
        f->players[remote + i] = tick <= h->known
            ? mp_unpack_player(h->remote[h->known - tick] + PAD * i)
            : prev->players[remote + i];
    }
    for(unsigned i = 0; i < MP_PLAYERS; ++i) {
        uint32_t old = prev->players[i].pad.buttons;
        mp_player_t *p = &f->players[i];
        p->pressed = p->pad.buttons & ~old;
        p->released = old & ~p->pad.buttons;
    }
    if(tick > h->known)
        memcpy(snapshot(m, tick), m->game.state, m->game.state_bytes);
    m->game.simulate(m->game.state, f);
}

static void confirm_next(mp_rollback_t *m) {
    ++m->confirmed;
    if(m->game.confirmed)
        m->game.confirmed(m->game.context, frame(m, m->confirmed));
}

static void reconcile(mp_rollback_t *m) {
    mp_history_t *h = &m->inputs;
    unsigned remote = m->lan->host ? 2 : 0;
    uint32_t through = h->tick < h->known ? h->tick : h->known;
    for(uint32_t t = m->confirmed + 1; t <= through; ++t) {
        uint8_t guess[PAIR];
        mp_pack_pair(guess, frame(m, t)->players + remote);
        if(memcmp(guess, h->remote[h->known - t], PAIR)) {
            memcpy(m->game.state, snapshot(m, t), m->game.state_bytes);
            ++m->corrections;
            for(; t <= h->tick; ++t)
                simulate(m, t);
            break;
        }
    }
    while(m->confirmed < through)
        confirm_next(m);
}

int mp_rollback_step(mp_rollback_t *m, const mp_session_t *local,
                     uint64_t now, mp_frame_t *out) {
    if(!m || !out || (local && (!local->limit || local->limit > 2 ||
                                out == &local->frame))) {
        errno = EINVAL;
        return -1;
    }
    mp_lan_t *lan = m->lan;
    mp_history_t *h = &m->inputs;
    if(lan->sync.data) {
        errno = EBUSY;
        return -1;
    }
    if(lan->error) {
        errno = lan->error;
        return -1;
    }
    if(!m->started) {
        m->started = true;
        lan->since = now;
    }
    bool searching = !lan->remote;
    uint32_t known = h->known;
    if(now - lan->since >= (searching ? 30000 : 5000)) {
        errno = lan->error = ETIMEDOUT;
        return -1;
    }
    if(mp_lan_receive(lan) < 0) {
        lan->error = errno;
        return -1;
    }
    if((searching && lan->remote) || known != h->known)
        lan->since = now;
    if(known != h->known)
        reconcile(m);

    bool advance = local && lan->remote && h->tick - m->confirmed < h->window;
    if(advance) {
        /* This protocol reserves tick zero and never wraps a match. */
        if(h->tick == UINT32_MAX - 1) {
            errno = lan->error = EOVERFLOW;
            return -1;
        }
        ++h->tick;
        mp_player_t *own = frame(m, h->tick)->players + (lan->host ? 0 : 2);
        memcpy(own, local->frame.players, 2 * sizeof(*own));
        memmove(h->local + 1, h->local, (2 * h->window - 1) * PAIR);
        mp_pack_pair(h->local[0], own);
        lan->retry = 0;
    }
    if((!lan->remote || h->tick) && mp_lan_send(lan, now) < 0) {
        lan->error = errno;
        return -1;
    }
    if(advance) {
        simulate(m, h->tick);
        if(h->tick <= h->known)
            confirm_next(m);
    }
    *out = *frame(m, h->tick);
    return advance;
}


int mp_rollback_checkpoint(mp_rollback_t *m, void *data, size_t bytes, uint64_t now) {
    if(!m || m->confirmed != m->inputs.tick) {
        errno = m ? EAGAIN : EINVAL;
        return -1;
    }
    return mp_lan_checkpoint(m->lan, data, bytes, now);
}

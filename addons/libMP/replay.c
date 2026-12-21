/* KallistiOS ##version##
   MPR1: magic, game, seed, tick count, fixed-size pad records, CRC-32. */
#include "wire.h"
#include <errno.h>
#include <string.h>

enum { HEADER = 16, FRAME = PAIR * 2, TRAILER = 4 };

size_t mp_replay_size(uint32_t ticks) {
    size_t limit = (SIZE_MAX - HEADER - TRAILER) / FRAME;
    if(ticks > limit) {
        errno = EOVERFLOW;
        return 0;
    }
    return HEADER + (size_t)ticks * FRAME + TRAILER;
}

int mp_record_begin(mp_recorder_t *rec, void *buffer, size_t capacity,
                    uint32_t game, uint32_t seed) {
    if(!rec || !buffer || !game || capacity < mp_replay_size(1)) {
        errno = EINVAL;
        return -1;
    }
    *rec = (mp_recorder_t){ buffer, capacity, 0 };
    memcpy(buffer, "MPR1", 4);
    put32(rec->buffer + 4, game);
    put32(rec->buffer + 8, seed);
    put32(rec->buffer + 12, 0);
    return 0;
}

int mp_record_append(mp_recorder_t *rec, const mp_frame_t *f) {
    if(!rec || !rec->buffer || !f || !f->tick || f->tick != rec->count + 1) {
        errno = EINVAL;
        return -1;
    }
    size_t end = mp_replay_size(f->tick);
    if(!end || end > rec->capacity) {
        errno = ENOSPC;
        return -1;
    }
    uint8_t *dst = rec->buffer + (end - TRAILER - FRAME);
    mp_pack_pair(dst, f->players);
    mp_pack_pair(dst + PAIR, f->players + 2);
    ++rec->count;
    return 0;
}

size_t mp_record_finish(mp_recorder_t *rec) {
    if(!rec || !rec->buffer || !rec->count) {
        errno = EINVAL;
        return 0;
    }
    size_t size = mp_replay_size(rec->count);
    if(!size || size > rec->capacity)
        return 0;
    put32(rec->buffer + 12, rec->count);
    put32(rec->buffer + (size - TRAILER), mp_crc32(rec->buffer, size - TRAILER));
    rec->buffer = NULL;
    return size;
}

int mp_replay_open(mp_replay_t *r, const void *data, size_t size, uint32_t game) {
    const uint8_t *p = data;
    if(!r || !p || !game || size < HEADER + FRAME + TRAILER ||
       memcmp(p, "MPR1", 4) || get32(p + 4) != game ||
       size != mp_replay_size(get32(p + 12)) ||
       mp_crc32(p, size - TRAILER) != get32(p + size - TRAILER)) {
        errno = EBADMSG;
        return -1;
    }
    for(size_t i = HEADER; i < size - TRAILER; i += PAD) {
        if(p[i] > 2) {
            errno = EBADMSG;
            return -1;
        }
    }
    *r = (mp_replay_t){ p + HEADER, get32(p + 12), get32(p + 8) };
    return 0;
}

int mp_replay_frame(const mp_replay_t *r, uint32_t tick, mp_frame_t *out) {
    if(!r || !r->records || !tick || tick > r->count || !out) {
        errno = EINVAL;
        return -1;
    }
    out->tick = tick;
    const uint8_t *p = r->records + (size_t)(tick - 1) * FRAME;
    for(unsigned i = 0; i < MP_PLAYERS; ++i, p += PAD) {
        mp_player_t player = mp_unpack_player(p);
        uint32_t old = tick > 1 ? mp_unpack_player(p - FRAME).pad.buttons : 0;
        if(player.source != MP_EMPTY)
            player.source = MP_REPLAY;
        player.pressed = player.pad.buttons & ~old;
        player.released = old & ~player.pad.buttons;
        out->players[i] = player;
    }
    return 0;
}

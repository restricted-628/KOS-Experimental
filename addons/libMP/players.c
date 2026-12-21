/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black */
#include <kos/multiplayer.h>
#include <errno.h>

static int fail(int error) {
    errno = error;
    return -1;
}

static void sample(mp_player_t *player, const mp_pad_t *pad) {
    uint32_t old = player->pad.buttons;
    player->connected = pad != NULL;
    player->pad = pad ? *pad : (mp_pad_t){0};
    player->pressed = player->pad.buttons & ~old;
    player->released = old & ~player->pad.buttons;
}

static int owner(const mp_session_t *s, unsigned port) {
    for(unsigned i = 0; i < s->limit; ++i)
        if(s->frame.players[i].port == (int)port)
            return (int)i;
    return -1;
}

int mp_init(mp_session_t *s, unsigned limit) {
    if(!s || !limit || limit > MP_PLAYERS)
        return fail(EINVAL);
    *s = (mp_session_t){ .limit = limit, .join_button = 1u << 3 }; /* CONT_START */
    for(unsigned i = 0; i < MP_PLAYERS; ++i)
        s->frame.players[i].port = MP_NO_PORT;
    return 0;
}

void mp_begin(mp_session_t *s) {
    ++s->frame.tick;
    for(unsigned i = 0; i < s->limit; ++i)
        s->frame.players[i].pressed = s->frame.players[i].released = 0;
}

int mp_join(mp_session_t *s, mp_source_t source, int port) {
    if(!s || source < MP_LOCAL || source > MP_REPLAY ||
       (source == MP_LOCAL ? (port < 0 || port >= MP_PLAYERS) : port != MP_NO_PORT))
        return fail(EINVAL);
    if(source == MP_LOCAL && owner(s, port) >= 0)
        return fail(EBUSY);
    for(unsigned i = 0; i < s->limit; ++i) {
        mp_player_t *p = &s->frame.players[i];
        if(p->source == MP_EMPTY) {
            *p = (mp_player_t){ .source = source, .port = port };
            return (int)i;
        }
    }
    return fail(ENOSPC);
}

int mp_leave(mp_session_t *s, unsigned player) {
    if(!s || player >= s->limit || s->frame.players[player].source == MP_EMPTY)
        return fail(EINVAL);
    s->frame.players[player] = (mp_player_t){ .port = MP_NO_PORT };
    return 0;
}

int mp_rebind(mp_session_t *s, unsigned player, unsigned port) {
    if(!s || player >= s->limit || port >= MP_PLAYERS ||
       s->frame.players[player].source != MP_LOCAL)
        return fail(EINVAL);
    mp_player_t *p = &s->frame.players[player];
    if(p->port == (int)port)
        return 0;
    if(owner(s, port) >= 0)
        return fail(EBUSY);
    sample(p, NULL);
    p->port = (int)port;
    return 0;
}

int mp_port_input(mp_session_t *s, unsigned port, const mp_pad_t *pad) {
    if(!s || port >= MP_PLAYERS)
        return fail(EINVAL);
    uint32_t buttons = pad ? pad->buttons : 0;
    uint32_t pressed = buttons & ~s->previous[port];
    s->previous[port] = buttons;
    int slot = owner(s, port);
    if(slot < 0 && (pressed & s->join_button)) {
        slot = mp_join(s, MP_LOCAL, port);
        if(slot < 0)
            return -1;
    }
    if(slot >= 0)
        sample(&s->frame.players[slot], pad);
    return 0;
}

int mp_submit(mp_session_t *s, unsigned player, const mp_pad_t *pad) {
    if(!s || player >= s->limit || s->frame.players[player].source <= MP_LOCAL)
        return fail(EINVAL);
    sample(&s->frame.players[player], pad);
    return 0;
}

int mp_viewport(unsigned view, unsigned count, unsigned width, unsigned height,
                mp_view_t *out) {
    if(!out || view >= count || count > MP_PLAYERS ||
       width < (count > 2 ? 2u : 1u) || height < (count > 1 ? 2u : 1u))
        return fail(EINVAL);
    bool split = count == 4 || (count == 3 && view < 2);
    unsigned x = split && (view & 1) ? width / 2 : 0;
    unsigned y = view >= (count == 2 ? 1u : 2u) ? height / 2 : 0;
    *out = (mp_view_t){ x, y, split && !x ? width / 2 : width - x,
                        count > 1 && !y ? height / 2 : height - y };
    return 0;
}

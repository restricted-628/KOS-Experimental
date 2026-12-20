/* KallistiOS ##version## */
#include <dc/sound/scene.h>
#include <errno.h>

static int fail(int error) {
    errno = error;
    return -1;
}

int snd_markers_arm(snd_marker_cursor_t *c, uint32_t source, uint32_t session,
                    uint32_t generation, const snd_marker_t *list, size_t count) {
    if(!c || !list || !count || !session || !generation)
        return fail(EINVAL);
    for(size_t i = 1; i < count; ++i)
        if(list[i].position < list[i - 1].position)
            return fail(EINVAL);
    *c = (snd_marker_cursor_t){list, count, 0, source, session, generation, 0};
    return 0;
}

int snd_event_post(snd_events_t *q, const snd_event_t *event) {
    if(!q || !event)
        return fail(EINVAL);
    if(q->count == SND_EVENTS_CAPACITY) {
        if(q->dropped != UINT32_MAX)
            ++q->dropped;
        return fail(ENOSPC);
    }
    q->items[(q->head + q->count) % SND_EVENTS_CAPACITY] = *event;
    ++q->count;
    return 0;
}

int snd_markers_update(snd_events_t *q, snd_marker_cursor_t *c, uint32_t source,
                       uint32_t session, uint32_t generation, uint64_t position) {
    if(!q || !c || !c->list)
        return fail(EINVAL);
    if(c->source != source || c->session != session || c->generation != generation ||
       position < c->position)
        return fail(ESTALE);
    c->position = position;
    while(c->next < c->count && c->list[c->next].position <= position) {
        const snd_marker_t *m = &c->list[c->next++];
        snd_event_t event = {source, session, generation, m->id, m->position, position};
        snd_event_post(q, &event);
    }
    return 0;
}

int snd_markers_poll(snd_events_t *q, snd_marker_cursor_t *c, uint32_t timeout_ms) {
    snd_port_playback_state_t state;
    uint32_t frames;
    if(!q || !c || !c->list)
        return fail(EINVAL);
    if(snd_port_playback_get_state(c->source, timeout_ms, &state))
        return -1;
    if(c->session != state.session || c->generation != state.start_token)
        return fail(ESTALE);
    if(snd_port_playback_get_total_frames(c->source, timeout_ms, &frames))
        return -1;
    return snd_markers_update(q, c, state.port, state.session, state.start_token, frames);
}

int snd_event_take(snd_events_t *q, snd_event_t *event) {
    if(!q || !event)
        return fail(EINVAL);
    if(!q->count)
        return 0;
    *event = q->items[q->head];
    q->head = (q->head + 1) % SND_EVENTS_CAPACITY;
    --q->count;
    return 1;
}

size_t snd_events_dispatch(snd_events_t *q, size_t budget,
                           void (*handler)(void *, const snd_event_t *), void *user) {
    snd_event_t event;
    size_t done = 0;
    if(q && handler) {
        while(done < budget && snd_event_take(q, &event) == 1) {
            handler(user, &event);
            ++done;
        }
    }
    return done;
}

int snd_events_route(snd_events_t *q, size_t budget, const snd_subscription_t *subs,
                     size_t count, unsigned *unmatched) {
    if(!q || !subs || !count) return fail(EINVAL);
    for(size_t i = 0; i < count; ++i)
        if(!subs[i].handler || !subs[i].session || !subs[i].generation)
            return fail(EINVAL);
    unsigned missed = 0, done = 0;
    if(budget > q->count) budget = q->count;
    snd_event_t event;
    while(done < budget && snd_event_take(q, &event) == 1) {
        bool found = false;
        for(size_t i = 0; i < count; ++i) {
            const snd_subscription_t *s = subs + i;
            if(s->source == event.source && s->session == event.session &&
               s->generation == event.generation) {
                found = true;
                s->handler(s->user, &event);
            }
        }
        if(!found) ++missed;
        ++done;
    }
    if(unmatched) *unmatched = missed;
    return (int)done;
}

int snd_midi_arm(snd_midi_cursor_t *c, const snd_midi_block_t *blocks, size_t count,
                 uint32_t session, unsigned port, uint32_t generation) {
    if(!c || !blocks || !count || count > 4096 || !session || port >= 8 || !generation)
        return fail(EINVAL);
    for(size_t i = 0; i < count; ++i)
        if(!blocks[i].data || !blocks[i].bytes ||
           (i && blocks[i].tick < blocks[i - 1].tick)) return fail(EINVAL);
    *c = (snd_midi_cursor_t){.blocks=blocks, .count=count, .port=port,
                            .session=session, .generation=generation};
    return 0;
}

int snd_midi_prepare(snd_midi_cursor_t *c, uint64_t tick, uint32_t args[4]) {
    if(!c || !c->blocks || !args) return fail(EINVAL);
    if(tick < c->tick) return fail(ESTALE);
    c->tick = tick;
    if(c->index == c->count || c->blocks[c->index].tick > tick) return 0;
    const snd_midi_block_t *b = c->blocks + c->index;
    uint32_t n = b->bytes - c->offset;
    args[0] = c->pending = n < 3 ? n : 3;
    for(unsigned i = 0; i < 3; ++i)
        args[i + 1] = i < c->pending ? b->data[c->offset + i] : 0;
    return 1;
}

int snd_midi_accepted(snd_midi_cursor_t *c, uint32_t session, unsigned port,
                      uint32_t generation) {
    if(!c || !c->pending) return fail(EINVAL);
    if(session != c->session || port != c->port || generation != c->generation)
        return fail(ESTALE);
    c->offset += c->pending;
    c->pending = 0;
    if(c->offset == c->blocks[c->index].bytes) {
        ++c->index;
        c->offset = 0;
    }
    return 0;
}

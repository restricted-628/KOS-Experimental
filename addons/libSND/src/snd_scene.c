/* KallistiOS ##version## */
#include <dc/sound/scene.h>
#include <errno.h>

#define CONTROL_FIELDS (SND_CHANNEL_UPDATE_VOLUME | SND_CHANNEL_UPDATE_PAN | \
                        SND_CHANNEL_UPDATE_FREQUENCY | SND_CHANNEL_UPDATE_ROUTING | \
                        SND_CHANNEL_UPDATE_FILTER)

static int invalid(void) {
    errno = EINVAL;
    return -1;
}

static bool valid(const snd_control_point_t *p) {
    return p && p->hz && p->hz <= (UINT32_MAX >> 10) &&
           p->cutoff <= 8191 && p->send <= 15 && p->direct <= 15;
}

static uint32_t interpolate(int32_t a, int32_t b, uint32_t t, uint32_t length) {
    return a + (int64_t)(b - a) * t / length;
}

int snd_control_eval(const snd_control_point_t *table, size_t count, uint32_t key,
                     snd_control_point_t *result) {
    if(!table || !count || !result)
        return invalid();
    size_t i = 0;
    for(size_t j = 0; j < count; ++j) {
        if(!valid(table + j) || (j && table[j].key <= table[j - 1].key))
            return invalid();
        if(table[j].key <= key)
            i = j;
    }
    const snd_control_point_t *a = table + i, *b = a + 1;
    if(key <= a->key || i + 1 == count) {
        *result = *a;
        return 0;
    }
    uint32_t t = key - a->key, duration = b->key - a->key;
    *result = (snd_control_point_t){
        .key = key,
        .hz = interpolate(a->hz, b->hz, t, duration),
        .cutoff = interpolate(a->cutoff, b->cutoff, t, duration),
        .volume = interpolate(a->volume, b->volume, t, duration),
        .pan = interpolate(a->pan, b->pan, t, duration),
        .direct = interpolate(a->direct, b->direct, t, duration),
        .send = interpolate(a->send, b->send, t, duration)
    };
    return 0;
}

int snd_spatial_project(const snd_control_point_t *source, int degrees,
                        uint32_t distance, uint32_t range, snd_control_point_t *out) {
    if(!valid(source) || !range || !out) return invalid();
    int angle = degrees % 360;
    if(angle < -180) angle += 360;
    if(angle > 180) angle -= 360;
    int side = angle < 0 ? -angle : angle;
    int rear = side > 90 ? side - 90 : 0;
    if(rear) side = 180 - side;
    snd_control_point_t point = *source;
    point.volume = distance >= range ? 0 :
        ((uint64_t)point.volume * (range - distance) + range / 2) / range;
    point.pan = angle < 0 ? 128 - (side * 128 + 45) / 90 : 128 + (side * 127 + 45) / 90;
    point.cutoff = (point.cutoff * (180 - rear) + 90) / 180;
    *out = point;
    return 0x80 | (point.pan >> 1);
}

static void apply(const snd_control_point_t *p, snd_channel_routing_t *r,
                  snd_channel_filter_t *f) {
    r->direct_level = p->direct;
    r->effect_send = p->send;
    for(unsigned i = 0; i < 5; ++i)
        f->level[i] = p->cutoff;
}

int snd_control_channel(unsigned channel, const snd_channel_config_t *base,
                        const snd_control_point_t *point, uint32_t fields) {
    if(!base || !valid(point) || !fields || (fields & ~CONTROL_FIELDS))
        return invalid();
    snd_channel_config_t config = *base;
    config.sample_rate = point->hz;
    config.volume = point->volume;
    config.pan = point->pan;
    apply(point, &config.routing, &config.filter);
    return snd_channel_update(channel, &config, fields);
}

int snd_control_stream(snd_stream_hnd_t stream, const snd_stream_config_t *base,
                       const snd_control_point_t *points, uint32_t fields) {
    if(!base || !base->channels || base->channels > 2 || !points ||
       !fields || (fields & ~CONTROL_FIELDS))
        return invalid();
    snd_stream_config_t config = *base;
    config.sample_rate = points[0].hz;
    for(unsigned i = 0; i < base->channels; ++i) {
        if(!valid(&points[i]) || points[i].hz != config.sample_rate)
            return invalid();
        snd_stream_channel_config_t *c = &config.channel[i];
        c->volume = points[i].volume;
        c->pan = points[i].pan;
        apply(&points[i], &c->routing, &c->filter);
    }
    return snd_stream_update(stream, &config, fields);
}

int snd_group_bind(snd_group_t *g, uint8_t id,
                   const snd_group_voice_t *voices, size_t count) {
    if(!g || !voices || !count || count > 64)
        return invalid();
    uint64_t seen = 0, mask = 0;
    for(size_t i = 0; i < count; ++i) {
        const snd_group_voice_t *v = voices + i;
        if(v->channel >= 64 || !v->rate || v->rate > (UINT32_MAX >> 10))
            return invalid();
        uint64_t bit = UINT64_C(1) << v->channel;
        if(seen & bit)
            return invalid();
        seen |= bit;
        if(v->group == id)
            mask |= bit;
    }
    if(!mask)
        return invalid();
    snd_group_mix_t unity = {65536, 0, 255};
    *g = (snd_group_t){voices, count, mask, 0, 0, id, unity, unity};
    return 0;
}

int snd_group_start(const snd_group_t *g) {
    return g && g->mask ? snd_channels_start_sync(g->mask) : invalid();
}

int snd_group_stop(const snd_group_t *g) {
    return g && g->mask ? snd_channels_stop_sync(g->mask) : invalid();
}

static snd_group_mix_t group_at(const snd_group_t *g, uint64_t elapsed) {
    if(elapsed >= g->duration)
        return g->to;
    uint32_t t = (uint32_t)elapsed;
    return (snd_group_mix_t){
        .pitch_q16 = interpolate(g->from.pitch_q16, g->to.pitch_q16, t, g->duration),
        .pan = (int)interpolate(g->from.pan + 255, g->to.pan + 255, t, g->duration) - 255,
        .volume = interpolate(g->from.volume, g->to.volume, t, g->duration)
    };
}

static uint32_t group_rate(uint32_t rate, uint32_t ratio) {
    return ((uint64_t)rate * ratio + 32768) >> 16;
}

int snd_group_fade(snd_group_t *g, uint64_t now, const snd_group_mix_t *target,
                   uint32_t duration) {
    if(!g || !g->mask || !target || now < g->started || target->pan < -255 ||
       target->pan > 255 || !target->pitch_q16 || target->pitch_q16 > 16u * 65536)
        return invalid();
    for(size_t i = 0; i < g->count; ++i) {
        const snd_group_voice_t *v = g->voices + i;
        if(v->group == g->id) {
            uint32_t hz = group_rate(v->rate, target->pitch_q16);
            if(!hz || hz > (UINT32_MAX >> 10))
                return invalid();
        }
    }
    snd_group_mix_t next = *target;
    g->from = group_at(g, now - g->started);
    g->started = now;
    g->duration = duration;
    g->to = next;
    return 0;
}

int snd_group_service(const snd_group_t *g, uint64_t now) {
    if(!g || !g->mask || now < g->started)
        return invalid();
    uint64_t elapsed = now - g->started;
    snd_group_mix_t mix = group_at(g, elapsed);
    snd_channel_config_t config = {0};
    for(size_t i = 0; i < g->count; ++i) {
        const snd_group_voice_t *v = g->voices + i;
        if(v->group != g->id)
            continue;
        int pan = v->pan + mix.pan;
        config.pan = pan < 0 ? 0 : pan > 255 ? 255 : pan;
        config.volume = (v->volume * mix.volume + 127) / 255;
        config.sample_rate = group_rate(v->rate, mix.pitch_q16);
        if(snd_channel_update(v->channel, &config, SND_CHANNEL_UPDATE_PAN |
                              SND_CHANNEL_UPDATE_VOLUME | SND_CHANNEL_UPDATE_FREQUENCY))
            return -1;
    }
    return elapsed >= g->duration;
}

int snd_modulation_eval(const snd_modulation_t *routes, size_t count, const snd_note_t *note,
                        uint16_t destination, snd_modulation_read_t read, void *user,
                        int32_t *result) {
    if(!routes || !count || count > 65536 || !note || note->bank > 127 ||
       note->program > 127 || note->drum > 1 || note->key > 127 ||
       !note->velocity || note->velocity > 127 || !result)
        return invalid();
    int64_t sum = 0;
    for(size_t i = 0; i < count; ++i) {
        const snd_modulation_t *r = routes + i;
        if(r->destination != destination || r->bank != note->bank ||
           r->program != note->program || r->drum != note->drum ||
           note->key < r->key_low || note->key > r->key_high ||
           note->velocity < r->velocity_low || note->velocity > r->velocity_high)
            continue;
        int32_t source = 32768, control = 32768;
        if((r->source || r->transform || r->control) && !read) return invalid();
        if((r->source || r->transform) && read(user, r->source, r->transform, &source))
            return -1;
        if(r->control && read(user, r->control, 0, &control)) return -1;
        if(source < -32768 || source > 32768 || control < -32768 || control > 32768)
            return invalid();
        sum += (int64_t)source * control * r->scale / (1LL << 30);
    }
    *result = sum < INT32_MIN ? INT32_MIN : sum > INT32_MAX ? INT32_MAX : (int32_t)sum;
    return 0;
}

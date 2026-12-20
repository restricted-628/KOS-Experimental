/* KallistiOS ##version## */
#include <dc/sound/mixer.h>
#include <errno.h>
#include <limits.h>

static unsigned limit(int x, int max) {
    return x < 0 ? 0 : x > max ? (unsigned)max : (unsigned)x;
}

int snd_engine_eval(const snd_control_point_t *table, size_t count, uint32_t rpm,
                    const snd_engine_bias_t *bias, snd_control_point_t *out) {
    snd_control_point_t point;
    if(!out || !bias || bias->semitones < -48 || bias->semitones > 48 ||
       bias->cents < -100 || bias->cents > 100) {
        errno = EINVAL;
        return -1;
    }
    if(snd_control_eval(table, count, rpm, &point)) return -1;
    /* Q24 powers of two for 1, 2, 4, ... 4096 cents. */
    static const uint32_t ratio[] = {
        16786910, 16796609, 16816024, 16854923, 16932989, 17090209, 17409040, 18064659, 19450897, 22550665, 30310900, 54761805, 178745705
    };
    int cents = bias->semitones * 100 + bias->cents;
    unsigned magnitude = cents < 0 ? -cents : cents;
    uint64_t scale = 1u << 24;
    for(unsigned bit = 0; magnitude; ++bit, magnitude >>= 1)
        if(magnitude & 1)
            scale = (scale * ratio[bit] + (1u << 23)) >> 24;
    uint64_t hz = cents < 0 ? (((uint64_t)point.hz << 24) + scale / 2) / scale :
                              ((uint64_t)point.hz * scale + (1u << 23)) >> 24;
    point.hz = hz > 192000 ? 192000 : hz ? (uint32_t)hz : 1;
    point.pan = limit(point.pan + bias->pan, 255);
    point.send = limit(point.send + bias->send, 15);
    point.cutoff = limit(point.cutoff + bias->cutoff, 8191);
    *out = point;
    return 0;
}

static int fail(int error) {
    errno = error;
    return -1;
}

int snd_engine_update(snd_engine_t *engine, uint32_t rpm, uint32_t fade_frames) {
    snd_control_point_t points[SND_ENGINE_LAYERS];
    if(!engine || !engine->mixer || fade_frames > INT_MAX) return fail(EINVAL);
    snd_mixer_t *mixer = engine->mixer;
    if(engine->session != mixer->session) return fail(ESTALE);
    for(unsigned i = 0; i < engine->count; ++i) {
        const snd_mix_voice_t *v = snd_mixer_status(mixer, engine->tokens[i]);
        const snd_engine_layer_t *layer = engine->layers + i;
        if(!v || !v->active || v->releasing) return fail(ESTALE);
        if(snd_engine_eval(layer->table, layer->count, rpm, &layer->bias, points + i))
            return -1;
    }
    for(unsigned i = 0; i < engine->count; ++i)
        if(snd_mixer_control(mixer, engine->tokens[i], points + i, fade_frames))
            return -1;
    return 0;
}

int snd_engine_stop(snd_engine_t *engine, uint32_t fade_frames) {
    if(!engine || fade_frames > INT_MAX) return fail(EINVAL);
    snd_mixer_t *mixer = engine->mixer;
    if(mixer && mixer->session == engine->session) {
        for(unsigned i = 0; i < engine->count; ++i) {
            uint32_t token = engine->tokens[i];
            const snd_mix_voice_t *v = snd_mixer_status(mixer, token);
            if(v && v->active && snd_mixer_stop(mixer, token, fade_frames))
                return -1;
        }
    }
    *engine = (snd_engine_t){0};
    return 0;
}

int snd_engine_start(snd_engine_t *engine, snd_mixer_t *mixer, snd_pack_t *pack,
                     const snd_engine_layer_t *layers, unsigned count,
                     uint8_t priority, uint32_t rpm) {
    if(!engine || !mixer || !mixer->voices || !pack || !layers ||
       !count || count > SND_ENGINE_LAYERS || mixer->capacity > 64)
        return fail(EINVAL);
    if(engine->mixer) return fail(EBUSY);
    unsigned available = 0;
    for(unsigned i = 0; i < mixer->capacity; ++i)
        if(!mixer->voices[i].active) ++available;
    if(count > available) return fail(ENOSPC);
    if(count > UINT32_MAX - mixer->generation) return fail(EOVERFLOW);

    snd_engine_t next = {.mixer=mixer, .session=mixer->session, .layers=layers};
    for(unsigned i = 0; i < count; ++i) {
        uint32_t token = snd_mixer_cue(mixer, pack, layers[i].cue, priority);
        if(!token) goto rollback;
        next.tokens[next.count++] = token;
        const snd_mix_voice_t *v = snd_mixer_status(mixer, token);
        if(!v || snd_mixer_loop(mixer, token, 0, v->clip.frames)) goto rollback;
    }
    if(snd_engine_update(&next, rpm, 0)) goto rollback;
    *engine = next;
    return 0;

rollback:
    {
        int error = errno;
        snd_engine_stop(&next, 0);
        return fail(error);
    }
}

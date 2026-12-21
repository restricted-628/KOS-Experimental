/* KallistiOS ##version## */
#include <dc/sound/mixer.h>
#include <errno.h>
#include <limits.h>
#include <string.h>

static int fail(int e) {
    errno = e;
    return -1;
}

int snd_slice_read(void *source, uint32_t offset, void *dst, size_t n) {
    const snd_slice_t *s = source;
    if(!s || !s->read_at || (!dst && n) || offset > s->bytes || n > s->bytes - offset ||
       s->base > UINT64_MAX - s->bytes)
        return fail(EINVAL);
    uint64_t at = s->base + offset;
    uint8_t *p = dst;
    while(n) {
        size_t want = n > INT_MAX ? INT_MAX : n;
        ptrdiff_t done = s->read_at(s->context, at, p, want);
        if(done < 0) return -1;
        if(!done || (size_t)done > want) return fail(EIO);
        at += done;
        p += done;
        n -= done;
    }
    return 0;
}

static uint32_t u16(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8;
}

static uint32_t u32(const uint8_t *p) {
    return u16(p) | u16(p + 2) << 16;
}

static bool wave(snd_clip_t *clip, const uint8_t *p, uint32_t size) {
    if(size < 12 || memcmp(p, "RIFF", 4) || u32(p + 4) != size - 8 || memcmp(p + 8, "WAVE", 4))
        return false;
    uint32_t bytes = 0, stride = 0;
    for(uint32_t pos = 12; pos < size;) {
        if(size - pos < 8) return false;
        const uint8_t *tag = p + pos, *data = tag + 8;
        uint32_t n = u32(tag + 4);
        pos += 8;
        if(n > size - pos || (n & 1) > size - pos - n) return false;
        if(!memcmp(tag, "fmt ", 4)) {
            if(stride || n < 16 || u16(data) != 1 ||
               (u16(data + 2) != 1 && u16(data + 2) != 2) ||
               (u16(data + 14) != 8 && u16(data + 14) != 16)) return false;
            clip->hz = u32(data + 4);
            clip->channels = data[2];
            clip->bits = data[14];
            stride = clip->channels * (clip->bits / 8);
            if(stride != u16(data + 12)) return false;
        }
        if(!memcmp(tag, "data", 4)) {
            if(bytes || !n) return false;
            bytes = n;
            clip->data = data;
        }
        pos += n + (n & 1);
    }
    if(!bytes || !stride || bytes % stride) return false;
    clip->frames = bytes / stride;
    return true;
}

static bool valid(const snd_mixer_t *m) {
    return m && m->voices && m->session && m->capacity && m->capacity <= 64 && m->hz >= 8000;
}

int snd_mixer_init(snd_mixer_t *m, snd_mix_voice_t *voices, unsigned count,
                   uint32_t hz, uint32_t session, snd_events_t *events) {
    if(!m || !voices || !count || count > 64 || hz < 8000 || hz > 192000 || !session)
        return fail(EINVAL);
    memset(voices, 0, sizeof(*voices) * count);
    *m = (snd_mixer_t){.voices=voices, .events=events, .hz=hz, .capacity=count, .session=session};
    return 0;
}

static void retire(snd_mix_voice_t *v) {
    if(v->loan.owner) snd_pack_release(&v->loan);
    v->active = false;
    v->markers = NULL;
    v->marker_count = 0;
    v->clip.data = NULL;
    v->clip.read = NULL;
    v->clip.user = v->clip.cache = NULL;
}

void snd_mixer_stop_all(snd_mixer_t *m) {
    if(valid(m))
        for(unsigned i = 0; i < m->capacity; ++i) retire(m->voices + i);
}

static snd_mix_voice_t *lookup(const snd_mixer_t *m, uint32_t token, bool active) {
    if(valid(m) && token) {
        for(unsigned i = 0; i < m->capacity; ++i) {
            snd_mix_voice_t *v = m->voices + i;
            if(v->token == token && (!active || v->active)) return v;
        }
    }
    errno = ESTALE;
    return NULL;
}

const snd_mix_voice_t *snd_mixer_status(const snd_mixer_t *m, uint32_t token) {
    return lookup(m, token, false);
}

static void ramp(snd_mix_ramp_t *r, int32_t end, uint32_t n) {
    int32_t d = end - r->value;
    r->end = end;
    if(!n) {
        r->value = end;
        return;
    }
    r->step = d / (int32_t)n;
    r->error = 0;
    r->remainder = (uint32_t)(d < 0 ? -d : d) % n;
}

static void advance(snd_mix_ramp_t *r, uint32_t n) {
    r->value += r->step;
    r->error += r->remainder;
    if(r->error >= n) {
        r->error -= n;
        r->value += r->end > r->value ? 1 : -1;
    }
}

/* Q15. Six dB per 32 steps with linear interpolation between octaves. */
static unsigned level(unsigned x, bool logarithmic) {
    if(!x) return 0;
    if(!logarithmic) return (x * 32768 + 127) / 255;
    unsigned distance = 255 - x;
    return (32768u - (distance & 31u) * 512u) >> (distance / 32);
}

static void change(snd_mixer_t *m, snd_mix_voice_t *v, const snd_mix_settings_t *s, uint32_t n) {
    unsigned gain = level(s->volume, m->logarithmic);
    unsigned left = s->pan <= 128 ? gain : gain * (255 - s->pan) / 127;
    unsigned right = s->pan >= 128 ? gain : gain * s->pan / 128;
    uint32_t rate = ((uint64_t)s->hz * 65536 + m->hz / 2) / m->hz;
    ramp(&v->rate, rate ? (int32_t)rate : 1, n);
    ramp(&v->left, left, n);
    ramp(&v->right, right, n);
    ramp(&v->send, level(s->send, false), n);
    ramp(&v->direct, v->direct.end, n);
    ramp(&v->cutoff, v->cutoff.end, n);
    v->duration = v->remaining = n;
}

static unsigned stride(const snd_clip_t *c) {
    return c->channels * (c->bits / 8);
}

uint32_t snd_mixer_play(snd_mixer_t *m, const snd_clip_t *c, uint8_t group,
                        uint8_t priority, uint8_t volume, uint8_t pan) {
    if(!valid(m) || !c || !c->hz || c->hz > 192000 || !c->frames ||
       (c->channels != 1 && c->channels != 2) || (c->bits != 8 && c->bits != 16) ||
       c->frames > UINT32_MAX / stride(c) || !!c->data == !!c->read ||
       (c->read && (!c->cache || c->cache_bytes < stride(c)))) {
        errno = EINVAL;
        return 0;
    }
    if(m->generation == UINT32_MAX) {
        errno = EOVERFLOW;
        return 0;
    }
    snd_mix_voice_t *v = NULL;
    for(unsigned i = 0; i < m->capacity; ++i) {
        snd_mix_voice_t *t = m->voices + i;
        if(!t->active) {
            v = t;
            break;
        }
        if(t->priority <= priority && (!v || t->priority < v->priority ||
           (t->priority == v->priority && t->token < v->token))) v = t;
    }
    if(!v) {
        errno = EBUSY;
        return 0;
    }
    snd_clip_t clip = *c;
    if(v->active) {
        retire(v);
        ++m->stolen;
    }
    *v = (snd_mix_voice_t){.clip=clip, .priority=priority, .group=group,
        .token=++m->generation, .active=true, .end=clip.frames, .marker=UINT32_MAX};
    v->direct.end = 32768;
    v->cutoff.end = 8191;
    change(m, v, &(snd_mix_settings_t){clip.hz, volume, pan, 0}, 0);
    return v->token;
}

uint32_t snd_mixer_cue(snd_mixer_t *m, snd_pack_t *pack, uint32_t id, uint8_t priority) {
    snd_asset_t asset = {0};
    snd_clip_t clip = {0};
    if(snd_pack_get(pack, id, &asset)) return 0;
    uint32_t token = 0;
    if(asset.type == SND_ASSET_WAVE && wave(&clip, asset.data, asset.bytes))
        token = snd_mixer_play(m, &clip, asset.group, priority, asset.volume, asset.pan);
    else errno = EINVAL;
    /* Transfer the sole borrow to this voice. retire() releases it once. */
    if(token) lookup(m, token, true)->loan = asset;
    else snd_pack_release(&asset);
    return token;
}

static uint16_t marker_at(const snd_mix_voice_t *v, uint32_t frame) {
    unsigned lo = 0, hi = v->marker_count;
    while(lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        if(v->markers[mid].position < frame)
            lo = mid + 1;
        else
            hi = mid;
    }
    return (uint16_t)lo;
}

/* Cache the next position so unmarked frames never scan a list. */
static void select_marker(snd_mix_voice_t *v, uint16_t index) {
    v->next_marker = index;
    if(index == v->marker_count) {
        v->marker = UINT32_MAX;
        return;
    }
    v->marker = (uint32_t)v->markers[index].position;
    v->marker_id = v->markers[index].id;
}

int snd_mixer_loop(snd_mixer_t *m, uint32_t token, uint32_t first, uint32_t end) {
    snd_mix_voice_t *v = lookup(m, token, true);
    if(!v) return -1;
    if((end || first) && (first >= end || end > v->clip.frames)) return fail(EINVAL);
    v->first = first;
    v->end = end ? end : v->clip.frames;
    v->looping = end != 0;
    if(v->markers)
        v->loop_marker = marker_at(v, first);
    if(v->at >= v->end) {
        if(v->markers)
            select_marker(v, v->loop_marker);
        v->at = first;
        v->fraction = 0;
        v->visited = false;
    }
    return 0;
}

int snd_mixer_marker(snd_mixer_t *m, uint32_t token, uint32_t frame, uint32_t id) {
    snd_mix_voice_t *v = lookup(m, token, true);
    if(!v) return -1;
    if(!m->events || (frame != UINT32_MAX && frame >= v->clip.frames)) return fail(EINVAL);
    v->markers = NULL;
    v->marker_count = 0;
    v->marker = frame;
    v->marker_id = id;
    return 0;
}

int snd_mixer_markers(snd_mixer_t *m, uint32_t token, const snd_marker_t *list, size_t count) {
    if(!count && !list)
        return snd_mixer_marker(m, token, UINT32_MAX, 0);
    snd_mix_voice_t *v = lookup(m, token, true);
    if(!v) return -1;
    if(!m->events || !list || !count || count > 4096) return fail(EINVAL);
    for(size_t i = 0; i < count; ++i)
        if(list[i].position >= v->clip.frames ||
           (i && list[i].position < list[i - 1].position))
            return fail(EINVAL);

    v->markers = list;
    v->marker_count = (uint16_t)count;
    v->loop_marker = marker_at(v, v->first);
    select_marker(v, marker_at(v, v->at + (uint32_t)v->visited));
    return 0;
}

static bool settings(const snd_mix_settings_t *s, uint32_t n) {
    return s && s->hz && s->hz <= 192000 && n <= INT_MAX;
}

int snd_mixer_set(snd_mixer_t *m, uint32_t token, const snd_mix_settings_t *s, uint32_t n) {
    snd_mix_voice_t *v = lookup(m, token, true);
    if(!v) return -1;
    if(!settings(s, n)) return fail(EINVAL);
    if(v->releasing) return fail(EBUSY);
    change(m, v, s, n);
    return 0;
}

int snd_mixer_control(snd_mixer_t *m, uint32_t token, const snd_control_point_t *p,
                      uint32_t n) {
    if(!p || p->send > 15 || p->direct > 15 || p->cutoff > 8191)
        return fail(EINVAL);
    snd_mix_settings_t mix = {p->hz, p->volume, p->pan, p->send * 17};
    if(snd_mixer_set(m, token, &mix, n)) return -1;
    snd_mix_voice_t *v = lookup(m, token, true);
    ramp(&v->direct, level(p->direct * 17, false), n);
    ramp(&v->cutoff, p->cutoff, n);
    return 0;
}

static void stop(snd_mix_voice_t *v, uint32_t n) {
    if(!n || v->paused) {
        retire(v);
        return;
    }
    ramp(&v->rate, v->rate.value, n);
    ramp(&v->send, v->send.value, n);
    ramp(&v->direct, v->direct.value, n);
    ramp(&v->cutoff, v->cutoff.value, n);
    ramp(&v->left, 0, n);
    ramp(&v->right, 0, n);
    v->remaining = v->duration = n;
    v->releasing = true;
}

int snd_mixer_stop(snd_mixer_t *m, uint32_t token, uint32_t n) {
    snd_mix_voice_t *v = lookup(m, token, true);
    if(!v) return -1;
    if(n > INT_MAX) return fail(EINVAL);
    stop(v, n);
    return 0;
}

int snd_mixer_group(snd_mixer_t *m, uint8_t group, const snd_mix_settings_t *s, uint32_t n) {
    if(!valid(m) || !settings(s,n)) return fail(EINVAL);
    for(unsigned i = 0; i < m->capacity; ++i) {
        snd_mix_voice_t *v = m->voices + i;
        if(v->active && v->group == group && !v->releasing) change(m,v,s,n);
    }
    return 0;
}

int snd_mixer_pause_group(snd_mixer_t *m, uint8_t group, bool paused) {
    if(!valid(m)) return fail(EINVAL);
    for(unsigned i = 0; i < m->capacity; ++i)
        if(m->voices[i].active && m->voices[i].group == group) m->voices[i].paused = paused;
    return 0;
}

int snd_mixer_stop_group(snd_mixer_t *m, uint8_t group, uint32_t n) {
    if(!valid(m) || n > INT_MAX) return fail(EINVAL);
    for(unsigned i = 0; i < m->capacity; ++i)
        if(m->voices[i].active && m->voices[i].group == group) stop(m->voices + i, n);
    return 0;
}

static const uint8_t *fetch(snd_mix_voice_t *v, uint32_t at) {
    const snd_clip_t *c = &v->clip;
    unsigned size = stride(c);
    if(c->data) return (const uint8_t *)c->data + at * size;
    if(at < v->cached || at - v->cached >= v->ready) {
        unsigned n = c->cache_bytes / size;
        if(n > c->frames - at) n = c->frames - at;
        if(c->read(c->user, at * size, c->cache, n * size)) return NULL;
        v->ready = n;
        v->cached = at;
    }
    return (const uint8_t *)c->cache + (at - v->cached) * size;
}

static bool sample(snd_mix_voice_t *v, uint32_t at, int *l, int *r) {
    const uint8_t *p = fetch(v, at);
    if(!p) return false;
    const uint8_t *q = p + (v->clip.channels - 1) * (v->clip.bits / 8);
    *l = v->clip.bits == 8 ? ((int)*p - 128) * 256 : (int16_t)u16(p);
    *r = v->clip.bits == 8 ? ((int)*q - 128) * 256 : (int16_t)u16(q);
    return true;
}

static inline int interpolate(int a, int b, int f) {
    /* Weights sum to 65536. Even the extrema fit in signed 32 bits. */
    return (a * (65536 - f) + b * f + 32768) >> 16;
}

static bool resample(snd_mix_voice_t *v, int *l, int *r) {
    if(!sample(v, v->at, l, r)) return false;
    if(!v->fraction) return true;
    uint32_t next = v->at + 1;
    if(next == v->end) {
        if(!v->looping || v->first == v->at) return true;
        next = v->first;
    }
    /* Decode both current samples before refilling even a one-frame cache. */
    int a, b;
    if(!sample(v, next, &a, &b)) return false;
    *l = interpolate(*l, a, v->fraction);
    *r = interpolate(*r, b, v->fraction);
    return true;
}

static int16_t clamp16(int x) {
    return x < -32768 ? -32768 : x > 32767 ? 32767 : x;
}

/* A marker is stamped with its output frame, once per crossing. */
static void mark(snd_mixer_t *m, snd_mix_voice_t *v, uint32_t first, uint32_t n) {
    while(v->marker >= first && v->marker - first < n) {
        /* Skip a dense span in one search once no more events can fit. */
        if(v->markers && m->events->count == SND_EVENTS_CAPACITY) {
            uint16_t end = marker_at(v, first + n);
            uint32_t lost = end - v->next_marker;
            uint32_t old = m->events->dropped;
            m->events->dropped = lost > UINT32_MAX - old ? UINT32_MAX : old + lost;
            select_marker(v, end);
            return;
        }
        snd_event_t event = {v->loan.id, m->session, v->token, v->marker_id,
                             m->rendered, m->rendered};
        snd_event_post(m->events, &event);
        if(!v->markers) return;
        select_marker(v, (uint16_t)(v->next_marker + 1));
    }
}

int snd_mixer_render(snd_mixer_t *m, int16_t *out, int16_t *send, unsigned frames) {
    if(!valid(m) || !out || send == out || frames > INT_MAX / 2 ||
       UINT64_MAX - m->rendered < frames) return fail(EINVAL);
    for(unsigned frame = 0; frame < frames; ++frame, ++m->rendered) {
        int l = 0, r = 0, sl = 0, sr = 0;
        for(unsigned i = 0; i < m->capacity; ++i) {
            snd_mix_voice_t *v = m->voices + i;
            if(!v->active || v->paused) continue;
            int a, b;
            if(!resample(v, &a, &b)) {
                v->error = errno ? errno : EIO;
                ++m->errors;
                retire(v);
                continue;
            }
            if(v->cutoff.value != 8191) {
                int k = v->cutoff.value + 1;
                /* Carry fractional progress even at the lowest cutoff. */
                v->history[0] += (a - (v->history[0] >> 13)) * k;
                v->history[1] += (b - (v->history[1] >> 13)) * k;
                a = v->history[0] >> 13;
                b = v->history[1] >> 13;
            }
            else {
                v->history[0] = a * 8192;
                v->history[1] = b * 8192;
            }
            a = a * v->left.value >> 15;
            b = b * v->right.value >> 15;
            if(v->direct.value == 32768) {
                l += a;
                r += b;
            }
            else {
                l += a * v->direct.value >> 15;
                r += b * v->direct.value >> 15;
            }
            if(send) {
                sl += a * v->send.value >> 15;
                sr += b * v->send.value >> 15;
            }
            ++v->rendered;
            uint32_t next = v->fraction + v->rate.value;
            unsigned step = next >> 16;
            v->fraction = next & 0xffffu;
            if(!step && !v->visited && v->marker == v->at)
                mark(m, v, v->at, 1);
            if(!step) v->visited = true;
            while(step) {
                uint32_t n = v->end - v->at;
                if(n > step) n = step;
                if(v->marker != UINT32_MAX && (!v->visited || v->marker != v->at))
                    mark(m, v, v->at, n);
                v->visited = false;
                v->at += n;
                step -= n;
                if(v->at == v->end) {
                    if(!v->looping) {
                        retire(v);
                        break;
                    }
                    v->at = v->first;
                    if(v->markers)
                        select_marker(v, v->loop_marker);
                    ++v->wraps;
                }
            }
            if(v->active && v->remaining) {
                advance(&v->rate, v->duration);
                advance(&v->left, v->duration);
                advance(&v->right, v->duration);
                advance(&v->send, v->duration);
                advance(&v->direct, v->duration);
                advance(&v->cutoff, v->duration);
                if(!--v->remaining && v->releasing) retire(v);
            }
        }
        *out++ = clamp16(l);
        *out++ = clamp16(r);
        if(send) {
            *send++ = clamp16(sl);
            *send++ = clamp16(sr);
        }
    }
    return (int)frames;
}

static int bus_check(const snd_bus_t *bus) {
    if(!bus || !valid(bus->mixer)) return fail(EINVAL);
    if(bus->session != bus->mixer->session) return fail(ESTALE);
    return 0;
}

int snd_bus_open(snd_bus_t *bus, snd_mixer_t *m, snd_stems_t *music) {
    if(!bus || !valid(m) || (music && (!music->read || music->rate != m->hz)))
        return fail(EINVAL);
    if(bus->mixer) return fail(EBUSY);
    *bus = (snd_bus_t){.mixer=m, .session=m->session, .music=music};
    return snd_bus_mix(bus, 255, 128, 0);
}

int snd_bus_mix(snd_bus_t *bus, uint8_t volume, uint8_t pan, uint32_t n) {
    if(bus_check(bus)) return -1;
    if(n > INT_MAX) return fail(EINVAL);
    unsigned gain = level(volume, false);
    bus->pan = pan;
    ramp(&bus->left, pan <= 128 ? gain : gain * (255 - pan) / 127, n);
    ramp(&bus->right, pan >= 128 ? gain : gain * pan / 128, n);
    bus->duration = bus->remaining = n;
    return 0;
}

int snd_bus_pause(snd_bus_t *bus, bool paused) {
    if(bus_check(bus)) return -1;
    bus->paused = paused;
    return 0;
}

int snd_bus_render(snd_bus_t *bus, int16_t *out, int16_t *send, unsigned frames) {
    if(bus_check(bus)) return -1;
    if(!out || send == out || frames > INT_MAX / 2 ||
       UINT64_MAX - bus->mixer->rendered < frames) return fail(EINVAL);
    if(bus->paused) {
        memset(out, 0, frames * 4);
        if(send) memset(send, 0, frames * 4);
        return frames;
    }
    unsigned done = 0;
    snd_stems_t *music = bus->music;
    while(done < frames) {
        unsigned n = frames - done;
        if(n > 256) n = 256;
        bool failed = false;
        unsigned backing = 0;
        if(music && !music->paused) {
            int count = snd_stems_render(music, bus->scratch, n);
            if(count < 0) return done ? (int)done : -1;
            backing = count;
            if(backing < n && (music->loop || music->position < music->frames)) {
                n = backing;
                failed = true;
            }
        }
        if(snd_mixer_render(bus->mixer, out, send, n) < 0)
            return done ? (int)done : -1;
        for(unsigned i = 0; i < n; ++i) {
            int l = out[0], r = out[1];
            if(i < backing) {
                l += bus->scratch[i * 2];
                r += bus->scratch[i * 2 + 1];
            }
            *out++ = clamp16(l * bus->left.value >> 15);
            *out++ = clamp16(r * bus->right.value >> 15);
            if(send) {
                send[0] = send[0] * bus->left.value >> 15;
                send[1] = send[1] * bus->right.value >> 15;
                send += 2;
            }
            if(bus->remaining) {
                advance(&bus->left, bus->duration);
                advance(&bus->right, bus->duration);
                --bus->remaining;
            }
        }
        done += n;
        if(failed) break;
    }
    return (int)done;
}

int snd_bus_stop(snd_bus_t *bus) {
    if(!bus) return fail(EINVAL);
    if(bus->mixer && bus->mixer->session == bus->session)
        snd_mixer_stop_all(bus->mixer);
    *bus = (snd_bus_t){0};
    return 0;
}

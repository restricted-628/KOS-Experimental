/* KallistiOS ##version## */
#include <dc/sound/stems.h>
#include <errno.h>
#include <limits.h>
#include <string.h>

static int invalid(void) {
    errno = EINVAL;
    return -1;
}

int snd_stems_mix(snd_stems_t *s, uint32_t mask, uint8_t volume, uint8_t pan,
                  uint32_t fade_frames) {
    if(!s || !s->read || !mask || (mask >> s->tracks) || fade_frames > INT32_MAX)
        return invalid();
    /* Q23 unity, with both sides at unity in the center. */
    int32_t gain = (volume * 8388608u + 127u) / 255u;
    int32_t level[2] = {pan <= 128 ? gain : gain * (255 - pan) / 127,
                        pan >= 128 ? gain : gain * pan / 128};
    for(unsigned i = 0; i < s->tracks; ++i) {
        if(!(mask & (1u << i)))
            continue;
        snd_stem_mix_t *mix = &s->mix[i];
        mix->remaining = mix->duration = fade_frames;
        for(unsigned c = 0; c < 2; ++c) {
            mix->target[c] = level[c];
            if(fade_frames) {
                int32_t delta = level[c] - mix->gain[c];
                mix->step[c] = delta / (int32_t)fade_frames;
                mix->remainder[c] = (uint32_t)(delta < 0 ? -delta : delta) % fade_frames;
                mix->error[c] = 0;
            }
            else
                mix->gain[c] = level[c];
        }
    }
    return 0;
}

int snd_stems_open(snd_stems_t *s, snd_asset_reader_t read, void *user,
                   uint32_t size, void *scratch, uint32_t scratch_bytes) {
    uint32_t header[8];
    if(!s || !read || size < sizeof(header) || !scratch)
        return invalid();
    if(read(user, 0, header, sizeof(header)))
        return -1;
    uint32_t rate = header[2], channels = header[3], tracks = header[4], frames = header[5];
    uint32_t stride = channels * tracks * 2;
    if(memcmp(header, "KOSSTEM", 8) || rate < 8000 || rate > 48000 ||
       !channels || channels > 2 || !tracks || tracks > SND_STEMS_MAX ||
       !frames || (uint64_t)frames * stride != size - 32 || scratch_bytes < stride)
        return invalid();
    *s = (snd_stems_t){.read = read, .user = user, .scratch = scratch,
        .capacity = scratch_bytes / stride, .rate = rate, .channels = channels,
        .tracks = tracks, .frames = frames, .marker = UINT32_MAX};
    return snd_stems_mix(s, (1u << tracks) - 1, 255, 128, 0);
}

int snd_stems_seek(snd_stems_t *s, uint32_t frame) {
    if(!s || !s->read || frame >= s->frames)
        return invalid();
    s->position = frame;
    return 0;
}

int snd_stems_marker(snd_stems_t *s, uint32_t frame) {
    if(!s || !s->read || (frame >= s->frames && frame != UINT32_MAX))
        return invalid();
    s->marker = frame;
    s->hits = 0;
    return 0;
}

static int16_t sample(const uint8_t *p) {
    return (int16_t)(p[0] | p[1] << 8);
}

static int16_t limit(int32_t value) {
    value >>= 11;
    return value > 32767 ? 32767 : value < -32768 ? -32768 : (int16_t)value;
}

int snd_stems_render(snd_stems_t *s, int16_t *stereo, unsigned frames) {
    if(!s || !s->read || !stereo || frames > UINT32_MAX / 4)
        return invalid();
    unsigned done = 0;
    uint32_t stride = s->tracks * s->channels * 2;
    while(!s->paused && done < frames) {
        if(s->position == s->frames && !s->loop)
            break;
        uint32_t start = s->position == s->frames ? 0 : s->position;
        unsigned n = frames - done;
        if(n > s->capacity)
            n = s->capacity;
        if(n > s->frames - start)
            n = s->frames - start;
        if(s->read(s->user, 32 + start * stride, s->scratch, n * stride))
            return done ? (int)done : -1;
        if(start != s->position && s->wraps != UINT32_MAX)
            ++s->wraps;
        if(s->marker >= start && s->marker < start + n && s->hits != UINT32_MAX)
            ++s->hits;
        const uint8_t *p = s->scratch;
        for(unsigned frame = 0; frame < n; ++frame) {
            int32_t left = 0, right = 0;
            for(unsigned i = 0; i < s->tracks; ++i) {
                snd_stem_mix_t *mix = &s->mix[i];
                left += sample(p) * (mix->gain[0] >> 12);
                right += sample(p + (s->channels - 1) * 2) * (mix->gain[1] >> 12);
                p += s->channels * 2;
                if(mix->remaining) {
                    --mix->remaining;
                    /* Carry the fractional step so long fades cannot stall.
                       The duration limit keeps the error sum in uint32_t. */
                    for(unsigned c = 0; c < 2; ++c) {
                        mix->gain[c] += mix->step[c];
                        mix->error[c] += mix->remainder[c];
                        if(mix->error[c] >= mix->duration) {
                            mix->error[c] -= mix->duration;
                            mix->gain[c] += mix->target[c] > mix->gain[c] ? 1 : -1;
                        }
                    }
                }
            }
            *stereo++ = limit(left);
            *stereo++ = limit(right);
        }
        done += n;
        s->position = start + n;
    }
    return (int)done;
}

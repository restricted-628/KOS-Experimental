/* KallistiOS ##version## */
/** \file dc/sound/mixer.h
    \brief Caller-owned SH-4 voices rendered into one PCM16 stream.
*/
#ifndef __DC_SOUND_MIXER_H
#define __DC_SOUND_MIXER_H
#include <dc/sound/pack.h>
#include <dc/sound/scene.h>
__BEGIN_DECLS

/** An archive or disc subrange. The reader returns the actual byte count
    or a negative error. A range can feed packs, stems and PCM voices. */
typedef struct snd_slice {
    ptrdiff_t (*read_at)(void *, uint64_t, void *, size_t);
    void *context;
    uint64_t base;
    uint32_t bytes;
} snd_slice_t;
int snd_slice_read(void *slice, uint32_t offset, void *dst, size_t bytes);

/** Unsigned PCM8 or little-endian signed PCM16, interleaved. Supply either
    data or a synchronous offset reader with a dedicated per-voice cache.
    All borrowed storage must survive the last render. No callback reentry. */
typedef struct snd_clip {
    const void *data;
    snd_asset_reader_t read;
    void *user, *cache;
    uint32_t cache_bytes, frames, hz;
    uint8_t channels, bits;
} snd_clip_t;

typedef struct snd_mix_settings {
    uint32_t hz;
    uint8_t volume, pan, send;
} snd_mix_settings_t;

typedef struct snd_mix_ramp {
    int32_t value, end, step;
    uint32_t error, remainder;
} snd_mix_ramp_t;

typedef struct snd_mix_voice {
    snd_clip_t clip;
    snd_asset_t loan;
    uint64_t rendered;
    uint32_t token, at, fraction, first, end, wraps, marker, marker_id;
    uint32_t cached, ready, remaining, duration;
    snd_mix_ramp_t rate, left, right, send;
    uint8_t priority, group;
    bool active, looping, releasing, paused, visited;
    int error;
} snd_mix_voice_t;

typedef struct snd_mixer {
    snd_mix_voice_t *voices;
    snd_events_t *events;
    uint64_t rendered;
    uint32_t hz, capacity, generation, session, stolen, errors;
    bool logarithmic;
} snd_mixer_t;

/** Initialize unused storage once per session. Capacity 1..64. A nonzero
    session attributes marker events across restarts. Set logarithmic before
    issuing a mix change to use logarithmic level steps instead of linear. */
int snd_mixer_init(snd_mixer_t *, snd_mix_voice_t *, unsigned capacity,
                   uint32_t hz, uint32_t session, snd_events_t *events);
/** Free slots first, otherwise replace the oldest lowest-priority voice
    if its priority is no higher than the new request. Zero is a failed token.
    For a pack cue, use its default group, gain and pan and hold a borrow. */
uint32_t snd_mixer_play(snd_mixer_t *, const snd_clip_t *, uint8_t group,
                        uint8_t priority, uint8_t volume, uint8_t pan);
uint32_t snd_mixer_cue(snd_mixer_t *, snd_pack_t *, uint32_t id, uint8_t priority);
/** A terminal record remains available until slot reuse. Copy it before
    further submissions. It confers no ownership of clip data. */
const snd_mix_voice_t *snd_mixer_status(const snd_mixer_t *, uint32_t token);
/** A half-open source interval. Pass (0,0) for one-shot playback.
    Editing past the cursor jumps to first. The key is never retriggered. */
int snd_mixer_loop(snd_mixer_t *, uint32_t token, uint32_t first, uint32_t end);
int snd_mixer_marker(snd_mixer_t *, uint32_t token, uint32_t frame, uint32_t id);
int snd_mixer_set(snd_mixer_t *, uint32_t token, const snd_mix_settings_t *,
                  uint32_t fade_frames);
int snd_mixer_stop(snd_mixer_t *, uint32_t token, uint32_t fade_frames);
int snd_mixer_group(snd_mixer_t *, uint8_t group, const snd_mix_settings_t *,
                    uint32_t fade_frames);
int snd_mixer_pause_group(snd_mixer_t *, uint8_t group, bool paused);
int snd_mixer_stop_group(snd_mixer_t *, uint8_t group, uint32_t fade_frames);
/** Finish all software reads and release pack loans. Caller serializes this
    with render and all other operations. Does not drain the output stream. */
void snd_mixer_stop_all(snd_mixer_t *);
/** Fill interleaved stereo. An optional separate stereo send buffer receives
    each post-pan voice scaled by send. A failed reader retires that voice
    and records its error. Other voices continue. No interrupt-context I/O. */
int snd_mixer_render(snd_mixer_t *, int16_t *out, int16_t *send, unsigned frames);

/** Apply transposition (-48..48 semitones) and detune (-100..100 cents) to
    a parameter table. Pan, filter and send biases saturate. */
typedef struct snd_engine_bias {
    int16_t semitones, cents, pan, cutoff, send;
} snd_engine_bias_t;
int snd_engine_eval(const snd_control_point_t *, size_t count, uint32_t rpm,
                    const snd_engine_bias_t *, snd_control_point_t *out);
__END_DECLS
#endif

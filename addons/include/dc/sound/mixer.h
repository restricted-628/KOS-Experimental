/* KallistiOS ##version## */
/** \file dc/sound/mixer.h
    \brief Caller-owned SH-4 voices rendered into one PCM16 stream.
*/
#ifndef __DC_SOUND_MIXER_H
#define __DC_SOUND_MIXER_H
#include <dc/sound/pack.h>
#include <dc/sound/scene.h>
#include <dc/sound/stems.h>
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
    snd_mix_ramp_t rate, left, right, send, direct, cutoff;
    int32_t history[2];
    uint8_t priority, group;
    bool active, looping, releasing, paused, visited;
    int error;
    const snd_marker_t *markers;
    uint16_t marker_count, next_marker, loop_marker;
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
/** Replace previous markers with one source frame, or disable with UINT32_MAX. */
int snd_mixer_marker(snd_mixer_t *, uint32_t token, uint32_t frame, uint32_t id);
/** Replace the marker set. Borrow up to 4096 markers sorted by source frame
    until replacement, disarm or voice retirement. Equal positions keep list
    order. Past frames fire only on a later loop. Pass NULL, 0 to disarm.
    Events carry the output frame and voice token. Dispatch on the owner thread. */
int snd_mixer_markers(snd_mixer_t *, uint32_t token, const snd_marker_t *list, size_t count);
int snd_mixer_set(snd_mixer_t *, uint32_t token, const snd_mix_settings_t *,
                  uint32_t fade_frames);
/** Route a software voice. A linear direct level and post-pan send each
    range from 0 to 15. Cutoff 0..8191 selects the coefficient of a one-pole
    low-pass, with 8191 bypassing it. All changes share one output-frame ramp.
    This filter has no dependence on AICA resonance or envelope registers. */
int snd_mixer_control(snd_mixer_t *, uint32_t token, const snd_control_point_t *,
                      uint32_t fade_frames);
int snd_mixer_stop(snd_mixer_t *, uint32_t token, uint32_t fade_frames);
int snd_mixer_group(snd_mixer_t *, uint8_t group, const snd_mix_settings_t *,
                    uint32_t fade_frames);
int snd_mixer_pause_group(snd_mixer_t *, uint8_t group, bool paused);
int snd_mixer_stop_group(snd_mixer_t *, uint8_t group, uint32_t fade_frames);
/** Finish all software reads and release pack loans. Caller serializes this
    with render and all other operations. Does not drain the output stream. */
void snd_mixer_stop_all(snd_mixer_t *);
/** Fill interleaved stereo. Fractional steps interpolate linearly across
    loop wraps and hold the last frame of a one-shot clip until it ends.
    An optional separate stereo send buffer receives
    each post-pan voice scaled by send. A failed reader retires that voice
    and records its error. Other voices continue. No interrupt-context I/O. */
int snd_mixer_render(snd_mixer_t *, int16_t *out, int16_t *send, unsigned frames);

/** One software group containing an exclusive mixer and optional synchronized
    music stems. Use separate buses for independently controlled groups.
    Start with zeroed storage. Serialize controls between renders. */
typedef struct snd_bus {
    snd_mixer_t *mixer;
    snd_stems_t *music;
    uint32_t session, remaining, duration;
    snd_mix_ramp_t left, right;
    bool paused;
    uint8_t pan; /* Target balance, including while muted. */
    int16_t scratch[512];
} snd_bus_t;

int snd_bus_open(snd_bus_t *, snd_mixer_t *, snd_stems_t *music);
/** Absolute master level and balance, preserving per-source settings. */
int snd_bus_mix(snd_bus_t *, uint8_t volume, uint8_t pan, uint32_t fade_frames);
/** A paused bus emits silence and freezes both transports and the fade. */
int snd_bus_pause(snd_bus_t *, bool paused);
/** Fill stereo PCM16. An optional separate stereo send receives the mixer
    send after master gain. Voices continue after the music ends. On a music
    read error return the completed prefix, or -1 if nothing was rendered. */
int snd_bus_render(snd_bus_t *, int16_t *out, int16_t *send, unsigned frames);
/** Retire all software voices and detach both sources. Does not seek music,
    release its source, or drain the hardware stream. */
int snd_bus_stop(snd_bus_t *);

/** Apply transposition (-48..48 semitones) and detune (-100..100 cents) to
    a parameter table. Pan, filter and send biases saturate. */
typedef struct snd_engine_bias {
    int16_t semitones, cents, pan, cutoff, send;
} snd_engine_bias_t;
int snd_engine_eval(const snd_control_point_t *, size_t count, uint32_t rpm,
                    const snd_engine_bias_t *, snd_control_point_t *out);
#define SND_ENGINE_LAYERS 16

typedef struct snd_engine_layer {
    uint32_t cue;
    const snd_control_point_t *table;
    size_t count;
    snd_engine_bias_t bias;
} snd_engine_layer_t;

typedef struct snd_engine {
    snd_mixer_t *mixer;
    const snd_engine_layer_t *layers;
    uint32_t session, tokens[SND_ENGINE_LAYERS];
    unsigned count;
} snd_engine_t;

/** Start up to 16 looping WAV cues together in free slots. Zero the engine
    first. Keep the mixer, immutable layer array and tables live through stop.
    Tables define absolute mix levels and rates. Each cue keeps its pack group.
    Serialize with rendering. No voice is stolen to make room for an engine. */
int snd_engine_start(snd_engine_t *, snd_mixer_t *, snd_pack_t *,
                     const snd_engine_layer_t *, unsigned count, uint8_t priority,
                     uint32_t rpm);
/** Validate all layers before changing any of them. ESTALE means a voice
    was lost or the mixer session changed. Stop before starting again. */
int snd_engine_update(snd_engine_t *, uint32_t rpm, uint32_t fade_frames);
/** Detach immediately. A fade keeps the mixer and pack loans live until
    the last rendered fade frame. Never stops a replacement voice. */
int snd_engine_stop(snd_engine_t *, uint32_t fade_frames);

__END_DECLS
#endif

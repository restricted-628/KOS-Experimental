/* KallistiOS ##version## */
/** \file dc/sound/scene.h
    \brief Thread-serviced audio controls and playback markers.
*/
#ifndef __DC_SOUND_SCENE_H
#define __DC_SOUND_SCENE_H
#include <dc/sound/stream.h>
#include <dc/sound/playback.h>
__BEGIN_DECLS

typedef struct snd_control_point {
    uint32_t key, hz;
    uint16_t cutoff;
    uint8_t volume, pan, direct, send;
} snd_control_point_t;

/** Evaluate a strictly increasing control table. Keys can represent elapsed
    milliseconds for fades or a continuous game parameter such as engine RPM.
    Endpoints clamp. The output is unchanged on invalid input. */
int snd_control_eval(const snd_control_point_t *table, size_t count, uint32_t key,
                     snd_control_point_t *result);

/** Submit one evaluated point. The template supplies the effect bus, filter
    enable, resonance and envelope rates. The selected cutoff is constant
    across all five filter levels. Use only on exclusive raw channels. */
int snd_control_channel(unsigned channel, const snd_channel_config_t *base,
                        const snd_control_point_t *point, uint32_t fields);
/** Supply one point per physical channel. Pitch must match for stereo. */
int snd_control_stream(snd_stream_hnd_t stream, const snd_stream_config_t *base,
                       const snd_control_point_t *points, uint32_t fields);

/** A channel belongs to at most one group. The caller owns the channels
    and their samples and supplies the original mix. Only bind raw channels.
    One serialized owner must remove a binding before reusing its channel. */
typedef struct snd_group_voice {
    uint32_t rate;
    uint8_t channel, group, volume, pan;
} snd_group_voice_t;

/** Volume multiplies the original level with 255 at unity. Pan is signed
    relative to the original. A Q16 pitch ratio of 65536 preserves pitch. */
typedef struct snd_group_mix {
    uint32_t pitch_q16;
    int16_t pan;
    uint8_t volume;
} snd_group_mix_t;

typedef struct snd_group {
    const snd_group_voice_t *voices;
    size_t count;
    uint64_t mask, started;
    uint32_t duration;
    uint8_t id;
    snd_group_mix_t from, to;
} snd_group_t;

/** Bind an immutable table, initially at unity. Apply delayed channel
    starts separately before issuing a synchronized start. */
int snd_group_bind(snd_group_t *group, uint8_t id,
                   const snd_group_voice_t *voices, size_t count);
int snd_group_start(const snd_group_t *group);
int snd_group_stop(const snd_group_t *group);
/** Replace the current ramp, continuous at now_ms. A zero duration steps
    to the target on the next service. Use one monotonic clock throughout. */
int snd_group_fade(snd_group_t *group, uint64_t now_ms,
                   const snd_group_mix_t *target, uint32_t duration_ms);
/** Submit absolute mix changes. 1 at target, 0 ramping, -1 on error.
    Updates are sequential. On error an earlier subset may have been queued.
    Repeating service is safe while the caller owns all member channels. */
int snd_group_service(const snd_group_t *group, uint64_t now_ms);

/** Finite, forward-only marker lists in frame or musical tick units.
    Start a new cursor for each loop, seek, new session or playback token.
    Position is inclusive. A later observed value indicates late delivery. */
typedef struct snd_marker {
    uint64_t position;
    uint32_t id;
} snd_marker_t;

typedef struct snd_marker_cursor {
    const snd_marker_t *list;
    size_t count, next;
    uint32_t source, session, generation;
    uint64_t position;
} snd_marker_cursor_t;

typedef struct snd_event {
    uint32_t source, session, generation, id;
    uint64_t position, observed;
} snd_event_t;

#define SND_EVENTS_CAPACITY 32
typedef struct snd_events {
    snd_event_t items[SND_EVENTS_CAPACITY];
    unsigned head, count;
    uint32_t dropped;
} snd_events_t;

int snd_markers_arm(snd_marker_cursor_t *cursor, uint32_t source,
                    uint32_t session, uint32_t generation,
                    const snd_marker_t *list, size_t count);
/** Feed an attributed absolute cursor. On overflow discard the newest events
    and count them in dropped. Zero the queue before first use. */
int snd_markers_update(snd_events_t *queue, snd_marker_cursor_t *cursor,
                       uint32_t source, uint32_t session, uint32_t generation,
                       uint64_t position);
/** Poll the current managed finite mono PCM16 generation, using its port,
    session and start_token as identity. Serialize with all commands. */
int snd_markers_poll(snd_events_t *queue, snd_marker_cursor_t *cursor,
                     uint32_t timeout_ms);
int snd_event_post(snd_events_t *queue, const snd_event_t *event);
/** Return 1 for an event, 0 for empty, -1 on invalid input. */
int snd_event_take(snd_events_t *queue, snd_event_t *event);
/** Invoke a handler in the caller's thread, at most budget times. */
size_t snd_events_dispatch(snd_events_t *queue, size_t budget,
                           void (*handler)(void *, const snd_event_t *), void *user);

__END_DECLS
#endif

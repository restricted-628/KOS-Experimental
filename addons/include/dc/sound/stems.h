/* KallistiOS ##version## */
/** \file dc/sound/stems.h
    \brief Sample-locked PCM16 stems for one ordinary stereo stream.
*/
#ifndef __DC_SOUND_STEMS_H
#define __DC_SOUND_STEMS_H
#include <dc/sound/pack.h>
#include <stdbool.h>
__BEGIN_DECLS

#define SND_STEMS_MAX 16
typedef struct snd_stem_mix {
    int32_t gain[2], target[2], step[2];
    uint32_t remaining, duration, error[2], remainder[2];
} snd_stem_mix_t;

typedef struct snd_stems {
    snd_asset_reader_t read;
    void *user;
    uint8_t *scratch;
    uint32_t capacity, rate, channels, tracks, frames, position, wraps;
    uint32_t marker, hits;
    bool loop, paused;
    snd_stem_mix_t mix[SND_STEMS_MAX];
} snd_stems_t;

/** Reader offsets start at the stem header. Keep the source and scratch
    exclusive until the last render completes. Use only one owner thread. */
int snd_stems_open(snd_stems_t *s, snd_asset_reader_t read, void *user,
                   uint32_t size, void *scratch, uint32_t scratch_bytes);
/** Select a subset with bit zero for track zero. Zero duration is immediate. */
int snd_stems_mix(snd_stems_t *s, uint32_t mask, uint8_t volume, uint8_t pan,
                  uint32_t fade_frames);
/** Seek the shared source. Set loop and paused between render calls.
    Queued audio is unaffected. */
int snd_stems_seek(snd_stems_t *s, uint32_t frame);
/** Count render crossings of one frame in hits. UINT32_MAX disarms.
    Rendering can precede playback by the entire buffered duration. */
int snd_stems_marker(snd_stems_t *s, uint32_t frame);
/** Fill interleaved stereo frames. Return frames rendered, short at end or on
    pause. On read failure, return a completed prefix or -1 if none. */
int snd_stems_render(snd_stems_t *s, int16_t *stereo, unsigned frames);
__END_DECLS
#endif

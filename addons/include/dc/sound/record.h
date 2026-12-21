/* KallistiOS ##version## */
/** \file dc/sound/record.h
    \brief Thread-serviced PCM16 WAV recording with bounded storage.
*/
#ifndef __DC_SOUND_RECORD_H
#define __DC_SOUND_RECORD_H

#include <kos/cdefs.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

__BEGIN_DECLS

/** Write at an absolute byte offset. Return bytes accepted, zero for
    backpressure or -1 with errno. Never retain data or reenter the recorder. */
typedef ptrdiff_t (*snd_record_writer_t)(void *, uint32_t, const void *, size_t);

typedef enum snd_record_state {
    SND_RECORD_IDLE, SND_RECORD_RUNNING, SND_RECORD_PAUSED,
    SND_RECORD_FINISHING, SND_RECORD_DONE
} snd_record_state_t;

typedef struct snd_recorder {
    snd_record_writer_t write_at;
    void *user;
    snd_record_state_t state;
    uint32_t rate, frames, limit, offset;
    uint16_t channels, cursor, pending;
    uint8_t buffer[512];
} snd_recorder_t;

/** Initialize fresh storage before first open. A zero initializer also works.
    Do not initialize a live recorder. Finish or abort it first. */
void snd_recorder_init(snd_recorder_t *);

/** One owner serializes all operations. Reopening a live recorder returns
    EBUSY. The sink must allow rewriting the first 44 bytes. Capacity
    includes the header.
    Keep it live until finish succeeds or abort returns. Rate 1..192000 Hz,
    one or two channels. For files use a fresh seekable binary stream opened
    without append. The caller retains responsibility for closing it.
    Inspect state and frames from the owner thread. Frames include pending data. */
int snd_recorder_open(snd_recorder_t *, uint32_t rate, unsigned channels,
                      snd_record_writer_t, void *user, uint32_t capacity);
int snd_recorder_memory(snd_recorder_t *, uint32_t rate, unsigned channels,
                        void *buffer, uint32_t capacity);
int snd_recorder_file(snd_recorder_t *, uint32_t rate, unsigned channels, FILE *);
int snd_recorder_pause(snd_recorder_t *, bool paused);

/** Submit interleaved PCM16 or 8-bit mu-law. Returns frames accepted, possibly
    short, or -1 with errno if none accepted. Advance input by exactly the
    returned count. The recorder owns a copy of any pending output. EAGAIN
    means retry later, ENOSPC means finish the complete frames already held.
    A paused recorder returns EBUSY. No interrupt context or overlapping buffers. */
int snd_recorder_pcm(snd_recorder_t *, const int16_t *, unsigned frames);
int snd_recorder_ulaw(snd_recorder_t *, const uint8_t *, unsigned frames);
/** Drain pending bytes without consuming more input. */
int snd_recorder_flush(snd_recorder_t *);
/** Drain, update sizes and flush the file. Retry finish on backpressure.
    On success the WAV spans 44 + frames * channels * 2 bytes. */
int snd_recorder_finish(snd_recorder_t *);
/** Detach the sink and discard pending output. Leaves an incomplete WAV. */
void snd_recorder_abort(snd_recorder_t *);

/** Convert signed PCM16 to one mu-law byte per sample or back. Input and
    output may not overlap. Useful for saving or transmitting SIP snippets. */
int snd_ulaw_encode(uint8_t *dst, const int16_t *src, size_t samples);
int snd_ulaw_decode(int16_t *dst, const uint8_t *src, size_t samples);

#define SND_SPEECH_WINDOWS 128
typedef struct snd_speech_template {
    uint32_t rate, id;
    unsigned count;
    uint8_t shape[SND_SPEECH_WINDOWS][8];
} snd_speech_template_t;

/** Build a speaker-trained isolated command or query in thread context.
    Input is mono PCM16 at 8000, 11025 or 16000 Hz. Leading and trailing
    16 ms windows below the peak-to-peak gate are skipped. Up to 128 whole
    windows after trimming. Returns ENODATA for silence or fewer than two
    windows. Keep sample rate, microphone and gate consistent across takes. */
int snd_speech_analyze(snd_speech_template_t *out, uint32_t id,
                       const int16_t *pcm, size_t samples, uint32_t rate,
                       unsigned gate);
/** Compare a query against a contiguous dictionary at the same rate. Returns
    1 for a unique winner within max_cost, 0 for an unknown command or tie,
    -1 for invalid input. cost receives the nearest distance (lower is better).
    Calibrate the threshold with held-out recordings. This is template matching
    for a small command vocabulary, without a language model. */
int snd_speech_match(const snd_speech_template_t *query,
                     const snd_speech_template_t *dictionary, size_t count,
                     unsigned max_cost, uint32_t *id, unsigned *cost);

__END_DECLS
#endif

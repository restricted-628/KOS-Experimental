/* KallistiOS ##version## */
#include <dc/sound/record.h>
#include <errno.h>
#include <limits.h>
#include <string.h>

#define HEADER_BYTES 44u

static int fail(int error) {
    errno = error;
    return -1;
}

static void put16(uint8_t *p, uint16_t n) {
    p[0] = n;
    p[1] = n >> 8;
}

static void put32(uint8_t *p, uint32_t n) {
    put16(p, n);
    put16(p + 2, n >> 16);
}

static void header(snd_recorder_t *r) {
    unsigned stride = r->channels * 2;
    uint32_t bytes = r->frames * stride;
    uint8_t *p = r->buffer;
    memcpy(p, "RIFF", 4);
    put32(p + 4, 36 + bytes);
    memcpy(p + 8, "WAVEfmt ", 8);
    put32(p + 16, 16);
    put16(p + 20, 1);
    put16(p + 22, r->channels);
    put32(p + 24, r->rate);
    put32(p + 28, r->rate * stride);
    put16(p + 32, stride);
    put16(p + 34, 16);
    memcpy(p + 36, "data", 4);
    put32(p + 40, bytes);
    r->offset = r->cursor = 0;
    r->pending = HEADER_BYTES;
}

void snd_recorder_init(snd_recorder_t *r) {
    if(r) *r = (snd_recorder_t){0};
}

int snd_recorder_open(snd_recorder_t *r, uint32_t rate, unsigned channels,
                      snd_record_writer_t writer, void *user, uint32_t capacity) {
    if(!r || !rate || rate > 192000 || channels < 1 || channels > 2 ||
       !writer || capacity < HEADER_BYTES)
        return fail(EINVAL);
    if(r->state != SND_RECORD_IDLE && r->state != SND_RECORD_DONE)
        return fail(EBUSY);
    *r = (snd_recorder_t){.rate=rate, .channels=channels, .write_at=writer,
        .user=user, .state=SND_RECORD_RUNNING,
        .limit=(capacity - HEADER_BYTES) / (2 * channels)};
    header(r);
    return 0;
}

static ptrdiff_t memory_write(void *dst, uint32_t pos, const void *src, size_t n) {
    memcpy((uint8_t *)dst + pos, src, n);
    return n;
}

int snd_recorder_memory(snd_recorder_t *r, uint32_t rate, unsigned channels,
                        void *buffer, uint32_t capacity) {
    if(!buffer) return fail(EINVAL);
    return snd_recorder_open(r, rate, channels, memory_write, buffer, capacity);
}

static ptrdiff_t file_write(void *dst, uint32_t pos, const void *src, size_t n) {
    FILE *file = dst;
    if(fseek(file, (long)pos, SEEK_SET)) return -1;
    size_t written = fwrite(src, 1, n, file);
    /* Do not retire a block until buffered I/O has accepted it. Retries
       seek back to the first unconfirmed byte, including on flush failure. */
    if(!written || fflush(file)) return -1;
    return (ptrdiff_t)written;
}

int snd_recorder_file(snd_recorder_t *r, uint32_t rate, unsigned channels, FILE *file) {
    if(!file) return fail(EINVAL);
    return snd_recorder_open(r, rate, channels, file_write, file,
                             LONG_MAX < UINT32_MAX ? LONG_MAX : UINT32_MAX);
}

static bool recording(const snd_recorder_t *r) {
    return r && (r->state == SND_RECORD_RUNNING || r->state == SND_RECORD_PAUSED);
}

int snd_recorder_pause(snd_recorder_t *r, bool paused) {
    if(!recording(r)) return fail(EINVAL);
    r->state = paused ? SND_RECORD_PAUSED : SND_RECORD_RUNNING;
    return 0;
}

int snd_recorder_flush(snd_recorder_t *r) {
    if(!r || !r->write_at) return fail(EINVAL);
    while(r->pending) {
        errno = 0;
        ptrdiff_t n = r->write_at(r->user, r->offset, r->buffer + r->cursor, r->pending);
        if(n < 0) return fail(errno ? errno : EIO);
        if(!n) return fail(EAGAIN);
        if(n > r->pending) return fail(EIO);
        r->offset += n;
        r->cursor += n;
        r->pending -= n;
    }
    r->cursor = 0;
    return 0;
}

static int16_t expand(uint8_t code) {
    unsigned v = code ^ 255;
    int magnitude = ((132 + 8 * (v & 15)) << ((v >> 4) & 7)) - 132;
    return v & 128 ? -magnitude : magnitude;
}

static int submit(snd_recorder_t *r, const int16_t *pcm, const uint8_t *ulaw,
                  unsigned frames) {
    if(!recording(r) || (!pcm && !ulaw && frames) || frames > INT_MAX ||
       frames > SIZE_MAX / (r->channels * (pcm ? 2u : 1u)))
        return fail(EINVAL);
    if(r->state == SND_RECORD_PAUSED) return fail(EBUSY);
    unsigned accepted = 0;
    while(accepted < frames) {
        if(snd_recorder_flush(r)) return accepted ? (int)accepted : -1;
        unsigned count = sizeof(r->buffer) / (2 * r->channels);
        if(count > frames - accepted) count = frames - accepted;
        if(count > r->limit - r->frames) count = r->limit - r->frames;
        if(!count) return accepted ? (int)accepted : fail(ENOSPC);
        unsigned samples = count * r->channels;
        if(pcm) {
            /* Both the Dreamcast and the host tools use little-endian PCM. */
            memcpy(r->buffer, pcm, samples * 2);
            pcm += samples;
        }
        else {
            for(unsigned i = 0; i < samples; ++i)
                put16(r->buffer + 2 * i, expand(*ulaw++));
        }
        r->pending = samples * 2;
        r->frames += count;
        accepted += count;
    }
    return (int)accepted;
}

int snd_recorder_pcm(snd_recorder_t *r, const int16_t *pcm, unsigned frames) {
    return submit(r, pcm, NULL, frames);
}

int snd_recorder_ulaw(snd_recorder_t *r, const uint8_t *data, unsigned frames) {
    return submit(r, NULL, data, frames);
}

int snd_recorder_finish(snd_recorder_t *r) {
    if(!r || r->state == SND_RECORD_IDLE) return fail(EINVAL);
    if(r->state == SND_RECORD_DONE) return 0;
    if(recording(r)) {
        if(snd_recorder_flush(r)) return -1;
        header(r);
        r->state = SND_RECORD_FINISHING;
    }
    if(snd_recorder_flush(r)) return -1;
    if(r->write_at == file_write) {
        FILE *file = r->user;
        if(fflush(file) || fseek(file, HEADER_BYTES + r->frames * r->channels * 2, SEEK_SET))
            return -1;
    }
    r->state = SND_RECORD_DONE;
    r->write_at = NULL;
    r->user = NULL;
    return 0;
}

void snd_recorder_abort(snd_recorder_t *r) {
    snd_recorder_init(r);
}

int snd_ulaw_encode(uint8_t *dst, const int16_t *src, size_t samples) {
    if(!dst || !src) return fail(EINVAL);
    for(size_t i = 0; i < samples; ++i) {
        int x = src[i];
        unsigned magnitude = (unsigned)(x < 0 ? -x : x) + 132;
        if(magnitude > 32767) magnitude = 32767;
        unsigned exponent = 0;
        while(magnitude >= 256) {
            magnitude >>= 1;
            ++exponent;
        }
        unsigned code = (exponent << 4) | ((magnitude >> 3) & 15);
        dst[i] = (x < 0 ? 127 : 255) ^ code;
    }
    return 0;
}

int snd_ulaw_decode(int16_t *dst, const uint8_t *src, size_t samples) {
    if(!dst || !src) return fail(EINVAL);
    for(size_t i = 0; i < samples; ++i) dst[i] = expand(src[i]);
    return 0;
}

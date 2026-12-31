/* Copyright (C) 2026 Joseph Black */
/* Original bounded descriptor queue and independent-file PCM transitions. */
#include "adx_stream_internal.h"
#include "adx_filter.h"
#include <string.h>
#define SEQUENCE_MAGIC UINT32_C(0x41445851)
static bool valid(const struct kosdec_adx_sequence *s) {
    return s && s->magic == SEQUENCE_MAGIC;
}
void kosdec_adx_sequence_init(struct kosdec_adx_sequence *s, bool repeat) {
    if(!s) return;
    memset(s, 0, sizeof(*s));
    s->magic = SEQUENCE_MAGIC;
    s->repeat = repeat;
}
enum kosdec_adx_status kosdec_adx_sequence_set_filter(struct kosdec_adx_sequence *s,
    kosdec_adx_pcm_filter filter, void *context) {
    if(!valid(s)) return KOSDEC_ADX_BAD_ARGUMENT;
    if(s->terminal) return s->terminal == KOSDEC_ADX_DONE ?
        KOSDEC_ADX_BAD_ARGUMENT : s->terminal;
    s->filter = filter;
    s->filter_context = filter ? context : NULL;
    return KOSDEC_ADX_DONE;
}
enum kosdec_adx_status kosdec_adx_sequence_enqueue(
    struct kosdec_adx_sequence *s, const struct kosdec_adx_source *source) {
    if(!valid(s) || !source || !source->read_at || !source->bytes)
        return KOSDEC_ADX_BAD_ARGUMENT;
    if(s->terminal) return s->terminal;
    if(s->count == KOSDEC_ADX_SEQUENCE_CAPACITY) return KOSDEC_ADX_NEED_OUTPUT;
    s->queue[(s->head + s->count) % KOSDEC_ADX_SEQUENCE_CAPACITY] = *source;
    ++s->count;
    return KOSDEC_ADX_MORE;
}
enum kosdec_adx_status kosdec_adx_sequence_start(struct kosdec_adx_sequence *s) {
    if(!valid(s)) return KOSDEC_ADX_BAD_ARGUMENT;
    if(s->terminal) return s->terminal;
    if(s->started) return KOSDEC_ADX_BAD_ARGUMENT;
    if(!s->count) return KOSDEC_ADX_NEED_INPUT;
    s->started = true;
    return KOSDEC_ADX_MORE;
}
enum kosdec_adx_status kosdec_adx_sequence_start_input_queue(struct kosdec_adx_sequence *s) {
    enum kosdec_adx_status status = kosdec_adx_sequence_start(s);
    if(status == KOSDEC_ADX_MORE) s->input_queue = true;
    return status;
}
void kosdec_adx_sequence_pause(struct kosdec_adx_sequence *s, bool paused) {
    if(valid(s) && !s->terminal) s->paused = paused;
}
void kosdec_adx_sequence_repeat(struct kosdec_adx_sequence *s, bool repeat) {
    if(valid(s) && !s->terminal) s->repeat = repeat;
}
void kosdec_adx_sequence_cancel(struct kosdec_adx_sequence *s) {
    if(valid(s) && !s->terminal) {
        if(s->active) kosdec_adx_stream_cancel(&s->reader);
        s->terminal = KOSDEC_ADX_CANCELLED;
    }
}
static void advance_queue(struct kosdec_adx_sequence *s) {
    unsigned head = s->head;
    s->head = (head + 1) % KOSDEC_ADX_SEQUENCE_CAPACITY;
    --s->count;
    if(s->repeat) {
        s->queue[(s->head + s->count) % KOSDEC_ADX_SEQUENCE_CAPACITY] = s->queue[head];
        ++s->count;
        ++s->requeues;
    }
}
/* Both combined and phased reads can stage the last byte. Keep the
   reader and its tag independent of a slot the producer may now reuse. */
static void check_input_queue(struct kosdec_adx_sequence *s) {
    const struct kosdec_adx_stream *r = &s->reader;
    if(s->input_queue && !s->input_complete &&
       r->input_bytes - r->byte_position == r->input_count - r->input_used) {
        advance_queue(s);
        s->input_complete = true;
    }
}
enum kosdec_adx_status media_adx_sequence_step_file(struct kosdec_adx_sequence *s) {
    if(s->terminal) return s->terminal;
    if(!s->active || s->paused) return KOSDEC_ADX_NEED_OUTPUT;
    enum kosdec_adx_status status = media_adx_stream_step_file(&s->reader);
    check_input_queue(s);
    if(status >= KOSDEC_ADX_DONE) s->terminal = status;
    return status;
}
struct kosdec_adx_sequence_result media_adx_sequence_read(
    struct kosdec_adx_sequence *s, int16_t *output, size_t capacity, bool separate_transport) {
    struct kosdec_adx_sequence_result r = {.status = KOSDEC_ADX_BAD_ARGUMENT};
    if(!valid(s) || (!output && capacity) ||
       (output && (uintptr_t)output % _Alignof(int16_t))) return r;
    if(s->active) r.tag = s->active_tag;
    else if(s->count) r.tag = s->queue[s->head].tag;
    if(s->active) r.source_frame = s->reader.source_frame;
    if(s->terminal) { r.status = s->terminal; return r; }
    if(!s->started) return r;
    r.status = KOSDEC_ADX_MORE;
    if(s->paused) return r;
    if(!capacity) { r.status = KOSDEC_ADX_NEED_OUTPUT; return r; }
    if(!s->active) {
        const struct kosdec_adx_source *source = &s->queue[s->head];
        kosdec_adx_stream_init(&s->reader, source->read_at, source->context,
                              source->bytes, false);
        s->active_tag = source->tag;
        s->input_complete = false;
        s->active = true;
    }
    struct kosdec_adx_stream_result step = media_adx_stream_read(
        &s->reader, output, capacity, separate_transport, false);
    check_input_queue(s);
    r.status = step.status;
    r.frames = step.frames;
    if(!s->admitted && s->reader.prepared && r.status < KOSDEC_ADX_DONE) {
        const struct kosdec_adx_decoder *d = &s->reader.decoder;
        /* stream's header step returns no PCM; validate before its next step. */
        if(d->loop.present || (s->format_ready &&
           (s->sample_rate != d->sample_rate || s->channels != d->channels))) {
            r.status = KOSDEC_ADX_UNSUPPORTED;
        }
        else {
            s->sample_rate = d->sample_rate;
            s->channels = d->channels;
            s->format_ready = s->admitted = true;
            if(r.status == KOSDEC_ADX_NEED_OUTPUT) r.status = KOSDEC_ADX_MORE;
        }
    }
    s->returned_frames += r.frames;
    media_adx_filter_pcm(s->filter, s->filter_context, s->channels, output, r.frames);
    if(r.status == KOSDEC_ADX_DONE) {
        if(!s->input_complete) advance_queue(s);
        ++s->completed_entries;
        s->active = s->admitted = false;
        if(s->count) r.status = KOSDEC_ADX_MORE;
    }
    if(r.status >= KOSDEC_ADX_DONE) s->terminal = r.status;
    return r;
}

struct kosdec_adx_sequence_result kosdec_adx_sequence_read(
    struct kosdec_adx_sequence *s, int16_t *output, size_t capacity) {
    return media_adx_sequence_read(s,output,capacity,false);
}

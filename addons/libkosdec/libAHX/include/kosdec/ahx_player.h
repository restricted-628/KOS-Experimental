/* Copyright (C) 2026 Joseph Black and Kyle Mayer */
#ifndef KOSDEC_AHX_PLAYER_H
#define KOSDEC_AHX_PLAYER_H

#include <kosdec/ahx_stream.h>
#include <kosdec/adx_player.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Borrow an already started AHX stream. Only the producer touches the
   stream until player stop or source release succeeds. Use a nonblocking
   provider on the shared executor. Stop the stream separately afterwards.
   The final coded granule can include padding. Continue through the footer
   but expose only the declared samples to the sound device. */
static inline struct kosdec_adx_stream_result kosdec_ahx_voice_read(
    void *context, int16_t *output, size_t capacity, uint32_t *rate) {
    struct kosdec_ahx_stream *stream = (struct kosdec_ahx_stream *)context;
    struct kosdec_ahx_decode_result r = kosdec_ahx_stream_service(stream, output, capacity);
    struct kosdec_adx_stream_result result = {KOSDEC_ADX_INVALID, 0};
    switch(r.status) {
        case KOSDEC_AHX_MORE: {
            struct kosdec_ahx_info info;
            if(!kosdec_ahx_stream_info(stream, &info)) break;
            *rate = info.rate;
            result.status = KOSDEC_ADX_MORE;
            result.frames = r.valid_samples;
            break;
        }
        case KOSDEC_AHX_NEED_INPUT:
            result.status = r.consumed ? KOSDEC_ADX_MORE : KOSDEC_ADX_NEED_INPUT;
            break;
        case KOSDEC_AHX_DONE: result.status = KOSDEC_ADX_DONE; break;
        case KOSDEC_AHX_IO_ERROR: result.status = KOSDEC_ADX_IO_ERROR; break;
        case KOSDEC_AHX_BAD_ARGUMENT: result.status = KOSDEC_ADX_BAD_ARGUMENT; break;
        case KOSDEC_AHX_TRUNCATED: result.status = KOSDEC_ADX_TRUNCATED; break;
        case KOSDEC_AHX_UNSUPPORTED: result.status = KOSDEC_ADX_UNSUPPORTED; break;
        default: break;
    }
    return result;
}

static inline int kosdec_ahx_player_init(struct kosdec_adx_player *player,
    struct kosdec_ahx_stream *stream, const struct kosdec_adx_player_config *config) {
    const struct kosdec_adx_voice voice = {kosdec_ahx_voice_read, stream};
    return kosdec_adx_player_init_voice(player, stream ? &voice : NULL, config);
}

static inline int kosdec_ahx_player_bind(struct kosdec_adx_player *player,
    struct kosdec_ahx_stream *stream) {
    const struct kosdec_adx_voice voice = {kosdec_ahx_voice_read, stream};
    return kosdec_adx_player_bind_voice(player, stream ? &voice : NULL);
}

#ifdef __cplusplus
}
#endif
#endif

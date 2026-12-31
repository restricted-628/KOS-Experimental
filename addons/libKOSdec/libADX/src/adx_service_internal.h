#ifndef MEDIA_ADX_SERVICE_INTERNAL_H
#define MEDIA_ADX_SERVICE_INTERNAL_H

#include <kosdec/adx_service.h>

/* Joint capacity is at most INT32_MAX bytes. Publish format readiness
   and the available DATA count together at the producer boundary. */
#define MEDIA_ADX_INPUT_FORMAT_READY UINT32_C(0x80000000)

/* Named bindings shared by first start and subsequent source changes. */
struct media_adx_binding {
    struct kosdec_adx_stream *stream;
    struct kosdec_adx_sequence *sequence;
    struct kosdec_adx_joint_reader *joint;
    struct kosdec_adx_wave *wave;
    struct kosdec_adx_au *au;
    struct kosdec_adx_aiff *aiff;
    struct kosdec_adx_spsd *spsd;
    const struct kosdec_adx_voice *voice;
};

enum kosdec_adx_status media_adx_pipe_init_voice(struct kosdec_adx_pipe *,
    const struct kosdec_adx_voice *, int16_t *, size_t, size_t);
enum kosdec_adx_status media_adx_service_init_voice(struct kosdec_adx_service *,
    const struct kosdec_adx_voice *, int16_t *, size_t, size_t);

/* One producer step. A nonzero, block-aligned limit caps an individual
   PCM reservation. Zero selects the normal workspace limit. */
struct kosdec_adx_stream_result media_adx_pipe_pump_limited(
    struct kosdec_adx_pipe *, size_t frame_limit, bool separate_transport);
/* Owner-side commit of a staged decoded-only discard. Terminal and both
   captured cursors must still match. A rejected commit leaves PCM intact. */
bool media_adx_pipe_discard_done(struct kosdec_adx_pipe *,
    uint32_t read, uint32_t write, uint32_t frames);
/* While awaiting DECINFO, allow header and control steps. Once the format
   is published, wait for the owner to admit the first PCM reservation. */
struct kosdec_adx_stream_result media_adx_service_step_limited(
    struct kosdec_adx_service *, size_t frame_limit, bool await_format_admission,
    bool separate_transport);
/* Serialized with decoder steps in the owner-driven compatibility binding. */
enum kosdec_adx_status media_adx_service_step_transport(struct kosdec_adx_service *, bool reload);

#endif

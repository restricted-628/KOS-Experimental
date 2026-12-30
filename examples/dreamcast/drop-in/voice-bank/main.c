/* Decode voice 0 into mixer-sized blocks without opening a sound device. */
#include <kos.h>
#include <kosdec/acx.h>
#include <kosdec/ahx_stream.h>
#include <string.h>

KOS_INIT_FLAGS(INIT_DEFAULT);

extern const unsigned char voices_data[];
extern const int voices_size;

static ptrdiff_t read_bank(void *context, uint64_t pos, void *dst, size_t bytes) {
    (void)context;
    if(pos >= (size_t)voices_size)
        return 0;
    size_t left = (size_t)voices_size - (size_t)pos;
    if(bytes > left)
        bytes = left;
    memcpy(dst, voices_data + pos, bytes);
    return bytes;
}

static enum kosdec_ahx_read_status read_voice(void *member, uint64_t pos,
        void *dst, size_t capacity, size_t *used) {
    if(pos > UINT32_MAX || kosdec_acx_read(member, pos, dst, capacity, used)
            != KOSDEC_ACX_OK || !*used)
        return KOSDEC_AHX_READ_ERROR;
    return KOSDEC_AHX_READ_BYTES;
}

static int decode(struct kosdec_ahx_stream *stream) {
    int16_t pcm[KOSDEC_AHX_GRANULE_SAMPLES];
    uint32_t samples = 0;
    for(;;) {
        struct kosdec_ahx_decode_result r = kosdec_ahx_stream_service(
            stream, pcm, KOSDEC_AHX_GRANULE_SAMPLES);
        /* Send only pcm[0..valid_samples) to a mixer. Ignore end padding. */
        samples += r.valid_samples;
        if(r.status == KOSDEC_AHX_DONE)
            break;
        if(r.status != KOSDEC_AHX_MORE && r.status != KOSDEC_AHX_NEED_INPUT)
            return 1;
    }
    struct kosdec_ahx_info info;
    if(!kosdec_ahx_stream_info(stream, &info) || samples != info.declared_samples)
        return 1;
    printf("Voice 0: %lu mono samples at %lu Hz\n",
           (unsigned long)samples, (unsigned long)info.rate);
    return 0;
}

int main(void) {
    struct kosdec_acx bank;
    struct kosdec_acx_member member;
    if(kosdec_acx_open(&bank, read_bank, NULL, voices_size) != KOSDEC_ACX_OK ||
            kosdec_acx_get(&bank, 0, &member) != KOSDEC_ACX_OK)
        return 1;

    size_t bytes = kosdec_ahx_stream_workspace_size();
    void *work = malloc(bytes);
    if(!work)
        return 1;
    struct kosdec_ahx_stream *stream = kosdec_ahx_stream_init(work, bytes);
    int rc = 1;
    if(stream && kosdec_ahx_stream_start(stream, read_voice, &member, member.bytes)) {
        rc = decode(stream);
        kosdec_ahx_stream_stop(stream);
    }
    free(work);
    return rc;
}

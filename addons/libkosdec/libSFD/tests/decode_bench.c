/* Copyright (C) 2026 Joseph Black */
/* Opt-in SH-4 diagnostic. Supply a short matching clip in /cd/wide.sfd. */
#include <kos.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <sh4zam/shz_matrix.h>
#include "../src/idct.h"
#include "../src/mpeg_internal.h"

#ifdef SFD_BENCH_AMX4
#include "../examples/video/oix_workspace.h"
static struct mapped_workspace decoder;
static void retire_decoder(void) {
    if(decoder.backing) workspace_release(&decoder);
}
#else
KOS_INIT_FLAGS(INIT_DEFAULT);
#endif
#define CHECK(test) do { \
    if(!(test)) { printf("DECODE FAIL line %d: %s\n", __LINE__, #test); exit(1); } \
} while(0)

static void check_transform(void) {
    enum { PITCH = 17, SPAN = 8 * PITCH + 2 };
    static float coeff[6 * 64], expected[6 * 64];
    static int16_t result[6 * 64];
    static float scratch[66];
    static uint8_t pixels[6][SPAN], reference[6][SPAN];
    unsigned seed = 1;
    shz_mat4x4_t matrix, after;
    for(unsigned i = 0; i < 16; ++i)
        matrix.elem[i] = i * 2.5f;
    shz_xmtrx_load_4x4(&matrix);
    /* Include partially coded macroblocks and mixed sparse/dense batches.
       The final short batch still exercises every destination guard. */
    for(unsigned block = 0, count = 1; block < 4096; count = count % 6 + 1) {
        struct sfd_idct_target target[6];
        if(count > 4096 - block) count = 4096 - block;
        for(unsigned j = 0; j < count; ++j) {
            static const uint8_t spans[] = {0, 3, 6, 10};
            unsigned edge = block + j < 64 ? 0 : (block + j) % 4;
            target[j] = (struct sfd_idct_target){
                .dst = pixels[j] + 1, .stride = PITCH, .low_span = spans[edge]
            };
            for(unsigned i = 0; i < 64; ++i) {
                seed = seed * 1664525u + 1013904223u;
                float value = block + j < 64 ? (i == block + j ? -175 : 0) :
                              (int)(seed >> 20) - 2048;
                if(edge && i / 8 + i % 8 > edge)
                    value = i == 63 && ((block + j) & 4) ? 1 : 0;
                coeff[j * 64 + i] = value;
            }
        }
        CHECK(!kosdec_sfd_private_idct_batch_f32(coeff, expected, count));
        CHECK(!kosdec_sfd_private_idct_batch(coeff, result, count));
        for(unsigned i = 0; i < count * 64; ++i)
            CHECK(expected[i] == result[i]);
        for(unsigned mode = 0; mode < 3; ++mode) {
            for(unsigned j = 0; j < count; ++j) {
                target[j].bias = mode == 2 && j < 4 ? 16 : 0;
                for(unsigned i = 0; i < SPAN; ++i)
                    pixels[j][i] = reference[j][i] = (uint8_t)(i * 23 + block + j);
                for(unsigned i = 0; i < 64; ++i) {
                    unsigned index = 1 + i / 8 * PITCH + i % 8;
                    int value = result[j * 64 + i] +
                        (mode ? -target[j].bias : reference[j][index]);
                    reference[j][index] = value < 0 ? 0 : value > 255 ? 255 : value;
                }
            }
            scratch[0] = 23.5f;
            scratch[65] = -37.25f;
            kosdec_sfd_private_idct_render(coeff, target, count, mode != 0, scratch + 1);
            CHECK(scratch[0] == 23.5f && scratch[65] == -37.25f);
            shz_xmtrx_store_4x4(&after);
            CHECK(!memcmp(&matrix, &after, sizeof(matrix)));
            CHECK(!memcmp(reference, pixels, count * SPAN));
        }
        block += count;
    }
    puts("DECODE 4096 blocks matched, XMTRX preserved");
}

static _Alignas(32) uint8_t coded[98304];

static void measure(struct kosdec_sfd_mpeg_stream *stream, const uint8_t *data, size_t length) {
    CHECK(stream);
    struct kosdec_sfd_demux demux;
    kosdec_sfd_demux_init(&demux);
    unsigned frames = 0;
    size_t pos = 0, payload = 0;
    uint64_t demux_us = 0, admit_us = 0, decode_us = 0;
    while(frames < 90) {
        struct kosdec_sfd_mpeg_frame frame;
        uint64_t start = timer_us_gettime64();
        int result = kosdec_sfd_mpeg_stream_pull(stream, &frame);
        decode_us += timer_us_gettime64() - start;
        if(result == KOSDEC_SFD_MPEG_STREAM_FRAME) {
            CHECK(!kosdec_sfd_mpeg_stream_release(stream));
            ++frames;
            continue;
        }
        CHECK(result == KOSDEC_SFD_MPEG_STREAM_NEED_INPUT && pos < length);
        struct kosdec_sfd_packet packet;
        size_t used;
        start = timer_us_gettime64();
        result = kosdec_sfd_demux_feed(&demux, data + pos, length - pos, true, &used, &packet);
        demux_us += timer_us_gettime64() - start;
        CHECK(result == KOSDEC_SFD_DEMUX_PACKET);
        pos += used;
        if(packet.stream_id != 0xe0)
            continue;
        start = timer_us_gettime64();
        result = kosdec_sfd_private_mpeg_write_packet(stream, &packet, &used);
        admit_us += timer_us_gettime64() - start;
        CHECK(result == KOSDEC_SFD_MPEG_STREAM_OK && used == packet.bytes);
        payload += used;
    }
    printf("DECODE frames=%u bytes=%lu demux_us=%lu admit_us=%lu decode_us=%lu\n",
           frames, (unsigned long)payload, (unsigned long)demux_us,
           (unsigned long)admit_us, (unsigned long)decode_us);
}

int main(void) {
#ifdef SFD_BENCH_AMX4
    CHECK(workspace_split());
    CHECK(!atexit(retire_decoder));
#endif
    check_transform();
#if defined(SFD_640X480)
    const enum kosdec_sfd_picture_profile profile = KOSDEC_SFD_PICTURE_640X480;
#elif defined(SFD_640X448)
    const enum kosdec_sfd_picture_profile profile = KOSDEC_SFD_PICTURE_640X448;
#elif defined(SFD_QVGA)
    const enum kosdec_sfd_picture_profile profile = KOSDEC_SFD_PICTURE_320X240;
#else
    const enum kosdec_sfd_picture_profile profile = KOSDEC_SFD_PICTURE_480X336;
#endif
    void *source = NULL;
    ssize_t length = fs_load("/cd/wide.sfd", &source);
    CHECK(length > 0);
#ifdef SFD_BENCH_AMX4
    /* Keep the input and heap placement fixed. Change only which view
       supplies the three pictures, without switching CCR mid-program. */
    const size_t state = kosdec_sfd_mpeg_stream_state_size();
    const size_t images = kosdec_sfd_mpeg_stream_pictures_size(profile);
    void *planes = memalign(32, images);
    CHECK(planes);
    CHECK(!workspace_acquire(&decoder, state + images, kosdec_sfd_mpeg_stream_workspace_alignment()));
    for(unsigned pass = 0; pass < 2; ++pass) {
        printf("DECODE AMX4 %s\n", pass ? "split" : "contiguous");
        struct kosdec_sfd_mpeg_stream *stream = pass ?
            kosdec_sfd_mpeg_stream_init_split(decoder.view, state, planes, images, coded, sizeof(coded), profile) :
            kosdec_sfd_mpeg_stream_init_profile(decoder.view, decoder.bytes, coded, sizeof(coded), profile);
        measure(stream, source, (size_t)length);
    }
    CHECK(!workspace_release(&decoder));
    free(planes);
#else
    size_t bytes = kosdec_sfd_mpeg_stream_workspace_size_for_profile(profile);
    void *work = memalign(32, bytes);
    CHECK(work);
    struct kosdec_sfd_mpeg_stream *stream = kosdec_sfd_mpeg_stream_init_profile(
        work, bytes, coded, sizeof(coded), profile);
    measure(stream, source, (size_t)length);
    free(work);
#endif
    free(source);
    puts("DECODE PASS");
    return 0;
}

/* Copyright (C) 2026 Joseph Black */
/* Opt-in SH-4 diagnostic. Supply a short matching clip in /cd/wide.sfd. */
#include <kos.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include <sh4zam/shz_matrix.h>
#include "../src/idct.h"
#include "../src/mpeg_internal.h"

KOS_INIT_FLAGS(INIT_DEFAULT);
#define CHECK(test) do { \
    if(!(test)) { printf("DECODE FAIL line %d: %s\n", __LINE__, #test); exit(1); } \
} while(0)

static void check_transform(void) {
    float coeff[64], expected[64];
    int16_t result[64];
    unsigned seed = 1;
    shz_mat4x4_t matrix, after;
    for(unsigned i = 0; i < 16; ++i)
        matrix.elem[i] = i * 2.5f;
    shz_xmtrx_load_4x4(&matrix);
    for(unsigned block = 0; block < 4096; ++block) {
        for(unsigned i = 0; i < 64; ++i) {
            seed = seed * 1664525u + 1013904223u;
            coeff[i] = block < 64 ? (i == block ? -175 : 0) : (int)(seed >> 20) - 2048;
        }
        /* Exercise the same sparse triangle as the decoder against the
           independent float transform, including signed coefficient limits. */
        bool low = block >= 3072;
        if(low) {
            for(unsigned i = 0; i < 64; ++i)
                if(i / 8 + i % 8 > 3)
                    coeff[i] = 0;
        }
        CHECK(!kosdec_sfd_private_idct_batch_f32(coeff, expected, 1));
        CHECK(!kosdec_sfd_private_idct_batch(coeff, result, 1));
        /* An odd pitch and unaligned base also exercise byte access.
           Compare the entire allocation, including untouched row padding. */
        uint8_t pixels[8 * 17 + 2], reference[sizeof(pixels)];
        for(unsigned i = 0; i < sizeof(pixels); ++i)
            pixels[i] = reference[i] = (uint8_t)(i * 23 + block);
        if(low)
            kosdec_sfd_private_idct_add_low(coeff, pixels + 1, 17);
        else
            kosdec_sfd_private_idct_add(coeff, pixels + 1, 17);
        for(unsigned i = 0; i < 64; ++i) {
            CHECK(expected[i] == result[i]);
            unsigned index = 1 + i / 8 * 17 + i % 8;
            int value = reference[index] + result[i];
            reference[index] = value < 0 ? 0 : value > 255 ? 255 : value;
        }
        CHECK(!memcmp(reference, pixels, sizeof(pixels)));
        for(int bias = 0; bias <= 16; bias += 16) {
            memset(pixels, 0xa5, sizeof(pixels));
            memset(reference, 0xa5, sizeof(reference));
            if(low)
                kosdec_sfd_private_idct_put_low(coeff, pixels + 1, 17, bias);
            else
                kosdec_sfd_private_idct_put(coeff, pixels + 1, 17, bias);
            for(unsigned i = 0; i < 64; ++i) {
                int value = result[i] - bias;
                reference[1 + i / 8 * 17 + i % 8] =
                    value < 0 ? 0 : value > 255 ? 255 : value;
            }
            CHECK(!memcmp(reference, pixels, sizeof(pixels)));
        }
    }
    shz_xmtrx_store_4x4(&after);
    CHECK(!memcmp(&matrix, &after, sizeof(matrix)));
    puts("DECODE 4096 blocks matched, XMTRX preserved");
}

static _Alignas(32) uint8_t coded[98304];

int main(void) {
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
    size_t bytes = kosdec_sfd_mpeg_stream_workspace_size_for_profile(profile);
    void *work = memalign(32, bytes);
    CHECK(work);
    struct kosdec_sfd_mpeg_stream *stream = kosdec_sfd_mpeg_stream_init_profile(
        work, bytes, coded, sizeof(coded), profile);
    CHECK(stream);
    void *source = NULL;
    ssize_t length = fs_load("/cd/wide.sfd", &source);
    CHECK(length > 0);
    const uint8_t *data = source;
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
        CHECK(result == KOSDEC_SFD_MPEG_STREAM_NEED_INPUT && pos < (size_t)length);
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
    free(source);
    free(work);
    puts("DECODE PASS");
    return 0;
}

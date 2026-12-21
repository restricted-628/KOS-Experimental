/* Same vectors on the host and Dreamcast. The target additionally checks
 * placement and synchronous VRAM readback without submitting a scene. */
#ifdef __sh__
#include <kos.h>
KOS_INIT_FLAGS(INIT_DEFAULT);
#else
#include <math.h>
#endif
#include "vq_encode.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static void check_texture(vq_image_t *images, unsigned count, vq_encode_options_t *o) {
    vq_texture_t result = {0};
    assert(vq_encode_runtime(images, count, o, &result) == 0);
    assert(result.fit.used_entries && result.fit.used_entries <= o->entries);
    assert(result.fit.iterations <= o->training->iterations);
    assert(result.fit.weighted_rms >= 0 && result.rms >= 0 && result.rms <= 255);
    assert(result.codebook_bytes == (o->compact ? o->entries*8 : 2048));
    assert(result.index_base == (o->compact ? 256-o->entries : 0));
    for (size_t i = result.codebook_bytes; i < result.bytes; ++i)
        assert((unsigned)result.data[i] - result.index_base < o->entries);
    static uint8_t copy[4096];
    if (result.width == result.height) {
        size_t bytes;
        unsigned entries;
        assert(!vq_vqf_size(result.width, result.format, result.levels > 1,
                            o->entries, &bytes, &entries));
        assert(entries == o->entries && bytes <= sizeof(copy));
        assert(!vq_vqf_write(&result, true, copy, sizeof(copy)));
        assert(bytes == 12 + entries*8 + result.bytes-result.codebook_bytes);
        assert(!memcmp(copy + 12, result.data, entries*8));
        for (size_t i = 0; i < result.bytes-result.codebook_bytes; ++i)
            assert(copy[12 + entries*8 + i] ==
                result.data[result.codebook_bytes + i] - result.index_base + 256-entries);
    }
#ifdef __sh__
    pvr_txr_surface_t surface;
    assert(((uintptr_t)result.data & 31) == 0);
    assert(pvr_txr_surface_alloc_vq(&surface, result.width, result.height,
        (pvr_txr_surface_format_t)result.format, result.codebook_bytes/8,
        result.levels > 1) == 0);
    assert(surface.byte_size == result.bytes && result.bytes <= sizeof(copy));
    assert(pvr_txr_surface_upload(&surface, result.data, result.bytes, PVR_TXR_TRANSFER_CPU) == 0);
    assert(pvr_txr_surface_readback(&surface, copy, result.bytes) == 0);
    assert(!memcmp(result.data, copy, result.bytes));
    pvr_txr_surface_release(&surface);
#else
    vq_texture_t host = {0};
    assert(vq_encode_texture(images, count, o, &host) == 0);
    assert(host.bytes == result.bytes && host.levels == result.levels);
    assert(!memcmp(host.data, result.data, host.bytes));
    assert(fabs(result.rms - host.rms) < .0001);
    vq_texture_free(&host);
#endif
    vq_texture_free(&result);
}

int main(void) {
#ifdef __sh__
    assert(pvr_init_defaults() == 0);
#endif
    /* One exact block, repeated. The hardware order must be TL BL TR BR. */
    uint8_t tile[8*8*3] = {0};
    for (unsigned i = 0; i < 64; ++i) {
        unsigned position = (i & 1) + 2*((i/8) & 1);
        for (unsigned c = 0; c < 3; ++c)
            tile[3*i+c] = position == c || position == 3 ? 255 : 0;
    }
    vq_image_t image = {.width=8, .height=8, .rgba=tile, .bytes=sizeof(tile)};
    vq_encode_options_t o;
    vq_encode_options_init(&o);
    o.format = VQ_RGB565;
    o.input = VQ_RGB8;
    o.entries = 8;
    o.compact = o.measure_rms = true;
    vq_texture_t exact = {0};
    assert(vq_encode_runtime(&image, 1, &o, &exact) == 0);
    assert(!memcmp(exact.data, (uint8_t[]){0,248,31,0,224,7,255,255}, 8));
    assert(exact.fit.used_entries == 1 && exact.rms == 0 && exact.bytes == 80);
    for (unsigned i = 64; i < 80; ++i)
        assert(exact.data[i] == 248);
    vq_texture_free(&exact);

    /* Quantized centroids leave one empty slot after the first update.
       Splitting the worst fit brings all four entries back into use. */
    static const uint8_t rb[16][2] = {
        {19,17}, {25,7}, {8,0}, {23,15}, {6,3}, {30,14}, {26,1}, {17,2},
        {30,19}, {0,20}, {3,10}, {15,2}, {25,16}, {4,8}, {27,19}, {31,15}
    };
    for (unsigned i = 0; i < 64; ++i) {
        unsigned block = (i/16)*4 + (i%8)/2;
        tile[i*3] = rb[block][0];
        tile[i*3+1] = 0;
        tile[i*3+2] = rb[block][1];
    }
    o.entries = 4;
    vq_texture_t split = {0};
    assert(!vq_encode_runtime(&image, 1, &o, &split));
    assert(split.fit.used_entries == 4 && split.fit.weighted_rms < 3.3f);
    vq_texture_free(&split);

    static uint8_t rgb[340*3+4], alpha[342];
    for (unsigned i = 0; i < 341; ++i) {
        rgb[1+3*i] = (uint8_t)(i*11);
        rgb[2+3*i] = (uint8_t)(i/3 + i*7);
        rgb[3+3*i] = (uint8_t)(i*i/17);
        alpha[1+i] = (uint8_t)(i*29);
    }
    vq_image_t levels[5];
    unsigned at = 1;
    for (unsigned l = 0; l < 5; ++l) {
        unsigned w = 16 >> l;
        levels[l] = (vq_image_t){.width=w, .height=w, .rgba=rgb+3*at-2,
            .bytes=w*w*3, .alpha=alpha+at, .alpha_bytes=w*w};
        at += w*w;
    }
    vq_training_t training;
    vq_training_init(&training);
    training.space = VQ_SPACE_YIQ;
    training.color_weights[1] = .75f;
    training.frequency_weights[3] = .5f;
    o.training = &training;
    o.entries = 16;
    o.input = VQ_BGR8;
    o.invert_alpha = true;
    for (unsigned f = 0; f <= VQ_ARGB4444; ++f) {
        o.format = (vq_format_t)f;
        for (unsigned compact = 0; compact < 2; ++compact) {
            o.compact = compact;
            o.mips = VQ_MIP_NONE;
            check_texture(levels, 1, &o);
            o.mips = VQ_MIP_LEGACY;
            check_texture(levels, 1, &o);
            o.mips = VQ_MIP_SUPPLIED;
            check_texture(levels, 5, &o);
        }
    }
    /* More distinct source blocks than entries in a full PVR book. */
    static uint8_t rgba[64*64*4];
    for (unsigned i = 0; i < sizeof(rgba); ++i)
        rgba[i] = (uint8_t)(i*17 + i*i/331);
    image = (vq_image_t){.width=64, .height=64, .rgba=rgba, .bytes=sizeof(rgba)};
    vq_encode_options_t full = o;
    full.input = VQ_RGBA8;
    full.entries = 256;
    full.mips = VQ_MIP_LEGACY;
    check_texture(&image, 1, &full);

    o.mips = VQ_MIP_NONE;
    levels[0].height = 8;
    check_texture(levels, 1, &o);
    levels[0].width = 8;
    levels[0].height = 16;
    check_texture(levels, 1, &o);
    o.mips = VQ_MIP_LEGACY;
    assert(vq_encode_runtime(levels, 1, &o, &exact) == -EINVAL);
    o.mips = VQ_MIP_QUALITY;
    assert(vq_encode_runtime(levels, 1, &o, &exact) == -ENOTSUP);
#ifdef __sh__
    assert(pvr_shutdown() == 0);
    puts("PASS libVQ SH-4 encoding and VRAM readback");
#else
    puts("libVQ runtime and host payloads match");
#endif
    return 0;
}

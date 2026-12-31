/* Copyright (C) 2026 Joseph Black */
#include <kosdec/san_pvr.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

struct mock { unsigned color, mask; const void *yuv, *alpha; } mock;
static int token;

int pvr_txr_surface_yuv_input_size(const pvr_txr_surface_t *s, pvr_txr_yuv_format_t format,
                                   size_t *size) {
    assert(format == PVR_TXR_YUV420);
    *size = s->width * s->height * 3 / 2;
    return 0;
}

int pvr_txr_surface_upload(const pvr_txr_surface_t *s, const void *src, size_t size,
                           pvr_txr_transfer_t transfer) {
    assert(transfer == PVR_TXR_TRANSFER_SQ && size == s->byte_size);
    mock.alpha = src;
    ++mock.mask;
    return 0;
}

int pvr_txr_surface_yuv_upload_async(const pvr_txr_surface_t *s, pvr_txr_yuv_format_t format,
    const void *src, size_t size, pvr_txr_request_t **out) {
    assert(format == PVR_TXR_YUV420 && size == s->width * s->height * 3 / 2);
    *out = (pvr_txr_request_t *)&token;
    mock.yuv = src;
    ++mock.color;
    return 0;
}

static void put(uint8_t *p, uint32_t v) {
    for(unsigned i = 0; i < 4; ++i)
        p[i] = (uint8_t)(v >> (8 * i));
}

int main(void) {
    _Alignas(32) uint8_t data[64 + 2 * 640] = {0};
    memcpy(data, "SAN ", 4);
    put(data + 4, 56);
    memcpy(data + 8, "YU0M", 4);
    put(data + 12, 2);
    put(data + 16, 16);
    put(data + 20, 16);
    put(data + 24, 640);
    put(data + 28, 384);
    put(data + 32, 256);
    put(data + 36, 0x70001);
    memcpy(data + 56, "DATA", 4);
    put(data + 60, 1280);
    struct kosdec_san s;
    struct kosdec_san_picture picture;
    assert(!kosdec_san_open(&s, data, sizeof(data)) && s.count == 2);
    assert(s.blend == KOSDEC_SAN_ALPHA256);
    assert(!kosdec_san_get(&s, 1, &picture));
    assert(picture.color == data + 704 && picture.mask == data + 1088);
    assert(kosdec_san_get(&s, 2, &picture) == ERANGE && picture.color == data + 704);
    pvr_txr_surface_t color = {.width = 16, .height = 16, .vram = data,
        .format = PVR_TXR_SURFACE_YUV422};
    pvr_txr_surface_t mask = {.width = 16, .height = 16, .vram = data + 512,
        .byte_size = 256, .mip_levels = 1, .format = PVR_TXR_SURFACE_PAL8BPP,
        .layout = PVR_TXR_SURFACE_TWIDDLED};
    pvr_txr_request_t *request;
    assert(kosdec_san_upload_async(&s, 1, &color, NULL, &request) == EINVAL);
    assert(!mock.color && !mock.mask && !request);
    assert(!kosdec_san_upload_async(&s, 1, &color, &mask, &request));
    assert(mock.color == 1 && mock.mask == 1 && request);
    assert(mock.yuv == picture.color && mock.alpha == picture.mask);
    for(size_t i = 0; i < sizeof(data); ++i)
        assert(kosdec_san_open(&s, data, i) == EBADMSG && s.count == 2);
    put(data + 12, UINT32_MAX);
    assert(kosdec_san_open(&s, data, sizeof(data)) == EBADMSG);
    put(data + 12, 2);
    put(data + 32, 0);
    put(data + 36, 1);
    put(data + 24, 384);
    put(data + 60, 768);
    assert(!kosdec_san_open(&s, data, 832));
    assert(!kosdec_san_upload_async(&s, 0, &color, NULL, &request));
    assert(mock.color == 2 && mock.mask == 1 && mock.yuv == data + 64);
    puts("SAN resident pictures and PVR upload PASS");
}

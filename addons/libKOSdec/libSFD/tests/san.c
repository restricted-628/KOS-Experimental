/* Copyright (C) 2026 Joseph Black */
#include <kosdec/san_player.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

struct mock { unsigned color, mask; const void *yuv, *alpha; } mock;
static int token;
static pvr_txr_request_state_t transfer;
static pvr_render_stage_t stage;
static unsigned calls, fail;
static pvr_image_packet_t captured[2];

int pvr_txr_request_get_status(const pvr_txr_request_t *request, pvr_txr_request_status_t *out) {
    assert(request == (pvr_txr_request_t *)&token);
    *out = (pvr_txr_request_status_t){transfer, 1, 0};
    return 0;
}
int pvr_txr_request_destroy(pvr_txr_request_t *request) {
    assert(request && transfer >= PVR_TXR_REQUEST_COMPLETE);
    return 0;
}
int pvr_render_ticket_get_stage(const pvr_render_ticket_t *ticket, pvr_render_stage_t *out) {
    assert(ticket->id == 22);
    *out = stage;
    return 0;
}
int pvr_set_pal_entries(uint32_t first, const uint32_t *data, size_t count) {
    assert(first == 512 && count == 256 && !data[0] && data[255] == 0xff000000u);
    return 0;
}
size_t pvr_txr_get_stride(void) { return 320; }
uint32_t pvr_txr_surface_pvr_format(const pvr_txr_surface_t *s) {
    assert(s->format == PVR_TXR_SURFACE_YUV422);
    return 3u << 27;
}
void pvr_poly_cxt_txr(pvr_poly_cxt_t *p, pvr_list_t list, int format, int w, int h,
                      pvr_ptr_t addr, pvr_filter_mode_t filter) {
    assert(w == 16 && h == 16);
    *p = (pvr_poly_cxt_t){.list=list, .texture=addr, .format=(uint32_t)format, .filter=filter,
        .depth.write=PVR_DEPTHWRITE_ENABLE, .blend={PVR_BLEND_SRCALPHA,PVR_BLEND_INVSRCALPHA}};
}
void pvr_poly_compile(pvr_poly_hdr_t *h, const pvr_poly_cxt_t *p) {
    *h = (pvr_poly_hdr_t){p->texture, p->blend.src, p->blend.dst, p->filter,
                           p->format, !!p->depth.write, !!p->txr.uv_clamp};
}
int pvr_list_prim(pvr_list_t list, const void *data, size_t n) {
    assert(list == PVR_LIST_TR_POLY && n == sizeof(captured));
    if(++calls == fail) {
        errno = ENOSPC;
        return -1;
    }
    memcpy(captured, data, n);
    return 0;
}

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
    assert(pvr_image_frame(3, 3, PVR_IMAGE_PING_PONG) == 1);
    assert(pvr_image_frame(3, 4, PVR_IMAGE_PING_PONG) == 0);
    assert(pvr_image_frame(1, UINT64_MAX, PVR_IMAGE_PING_PONG) == 0);
    assert(pvr_image_frame(3, 8, PVR_IMAGE_ONCE) == 2);
    assert(!kosdec_san_palette(2) && kosdec_san_palette(4) == EINVAL);
    struct kosdec_san_slot slot = {.color=&color, .mask=&mask}, *chosen;
    assert(kosdec_san_update(&s, 3, PVR_IMAGE_LOOP, &slot, 1, &chosen) == EAGAIN);
    assert(!chosen && slot.ordinal == 1);
    transfer = PVR_TXR_REQUEST_CONVERTING;
    assert(kosdec_san_drain(&slot, 1) == EBUSY);
    assert(kosdec_san_sample(&slot) == EINVAL);
    transfer = PVR_TXR_REQUEST_COMPLETE;
    assert(!kosdec_san_update(&s, 3, PVR_IMAGE_LOOP, &slot, 1, &chosen));
    assert(chosen == &slot);
    pvr_image_point_t points[8];
    pvr_image_rect(points, 4, 6, 32, 32, 1, 0, 0, 16, 16, 0xffffffff, 18);
    points[3].x = 45;
    points[3].u = 8;
    points[3].argb = 0x12345678;
    memcpy(points+4, points, 4*sizeof(*points));
    size_t submitted;
    fail = 2;
    assert(kosdec_san_draw(chosen, 2, PVR_FILTER_NONE, points, 2, &submitted) == ENOSPC);
    assert(submitted == 1 && slot.sampled);
    assert(captured[0].header.src == PVR_BLEND_ZERO && !captured[0].header.depth_write);
    assert(captured[1].header.dst == PVR_BLEND_ONE && captured[1].header.depth_write);
    assert(captured[0].vertices[3].x == 45 && captured[1].vertices[3].u == 0.5f);
    assert(!captured[0].vertices[3].oargb && captured[1].vertices[3].oargb == 18);
    assert(captured[1].vertices[3].argb == 0x12345678);
    assert(kosdec_san_drain(&slot, 1) == EBUSY);
    const pvr_render_ticket_t ticket = {22};
    assert(!kosdec_san_submitted(&slot, 1, &ticket));
    assert(kosdec_san_update(&s, 0, PVR_IMAGE_LOOP, &slot, 1, &chosen) == EAGAIN);
    assert(!slot.request && !chosen);
    stage = PVR_RENDER_STAGE_COMPLETE;
    assert(!kosdec_san_update(&s, 1, PVR_IMAGE_LOOP, &slot, 1, &chosen));
    assert(mock.color == 2 && mock.mask == 2);
    assert(!kosdec_san_drain(&slot, 1));
    assert(kosdec_san_update(&s, 0, PVR_IMAGE_LOOP, &slot, 1, &chosen) == EAGAIN);
    transfer = PVR_TXR_REQUEST_FAILED;
    assert(kosdec_san_drain(&slot, 1) == EIO);
    assert(!kosdec_san_drain(&slot, 1));
    mock = (struct mock){0};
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
    assert(mock.color == 1 && !mock.mask && mock.yuv == data + 64);
    puts("SAN resident pictures and PVR upload PASS");
}

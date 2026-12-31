/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black

   Compare two simultaneously sampled VQ views of one physical book
   against independently backed reference textures. */

#include <stdlib.h>
#include <errno.h>
#include <stdalign.h>
#include <stdio.h>
#include <string.h>
#include <kos.h>
#include "vq_animation.h"

KOS_INIT_FLAGS(INIT_DEFAULT);

#include "assets.h"

/* These calls drive the comparison even when the game defines NDEBUG. */
#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "shared VQ failed at line %d (%s)\n", __LINE__, #expr); \
        abort(); \
    } \
} while (0)

static alignas(32) uint16_t expected[RTT_W * RTT_H], actual[RTT_W * RTT_H];

static unsigned lit(const uint16_t *pixels) {
    unsigned n = 0;
    for (unsigned i = 0; i < RTT_W * RTT_H; ++i)
        n += pixels[i] != 0;
    return n;
}

static void draw_half(const vq_shared_dc_view_t *view, unsigned half,
                      pvr_filter_mode_t filter) {
    pvr_poly_cxt_t cxt;
    alignas(32) pvr_poly_hdr_t hdr;
    float x = half * SIDE;
    alignas(32) pvr_vertex_t v[4] = {
        { .flags=PVR_CMD_VERTEX, .x=x, .y=0, .z=1, .u=0, .v=0, .argb=0xffffffff },
        { .flags=PVR_CMD_VERTEX, .x=x+SIDE, .y=0, .z=1, .u=1, .v=0, .argb=0xffffffff },
        { .flags=PVR_CMD_VERTEX, .x=x, .y=SIDE, .z=1, .u=0, .v=1, .argb=0xffffffff },
        { .flags=PVR_CMD_VERTEX_EOL, .x=x+SIDE, .y=SIDE, .z=1, .u=1, .v=1, .argb=0xffffffff },
    };
    pvr_poly_cxt_txr(&cxt, PVR_LIST_OP_POLY, view->format,
                     view->width, view->height, view->address, filter);
    cxt.gen.culling = PVR_CULLING_NONE;
    pvr_poly_compile(&hdr, &cxt);
    CHECK(pvr_prim(&hdr, sizeof(hdr)) == 0);
    CHECK(pvr_prim(v, sizeof(v)) == 0);
}

static void capture(const pvr_txr_surface_t *rtt, const pvr_txr_surface_t pair[2],
                    vq_shared_dc_t *group, pvr_filter_mode_t filter,
                    uint16_t *result) {
    pvr_render_ticket_t ticket;
    CHECK(pvr_wait_ready() == 0);
    CHECK(pvr_txr_surface_begin_render(rtt, RTT_W, RTT_H) == 0);
    CHECK(pvr_list_begin(PVR_LIST_OP_POLY) == 0);
    vq_shared_dc_view_t views[2];
    for (unsigned i = 0; i < 2; ++i) {
        if (group) {
            /* Draw consecutive animation frames beside one another. Keep
               the independent reference path below for comparison. */
            pvr_image_view_t view;
            CHECK(vq_animation_sample(group, 0, 2, i, PVR_IMAGE_LOOP, &view) == 0);
            alignas(32) pvr_image_batch_t batch;
            pvr_image_point_t corners[4];
            pvr_image_rect(corners, i*SIDE, 0, SIDE, SIDE, 1, 0, 0, SIDE, SIDE, 0xffffffff, 0);
            CHECK(pvr_image_prepare(&batch, &view, NULL, PVR_IMAGE_OPAQUE, filter, 0) == 0);
            pvr_image_build(&batch, corners);
            CHECK(pvr_prim(batch.packets, sizeof(batch.packets[0])) == 0);
            continue;
        }
        {
            pvr_ptr_t address;
            CHECK(pvr_txr_surface_get_texture_address(&pair[i], &address) == 0);
            views[i] = (vq_shared_dc_view_t){address, SIDE, SIDE,
                        pvr_txr_surface_pvr_format(&pair[i])};
        }
        draw_half(&views[i], i, filter);
    }
    CHECK(pvr_list_finish() == 0);
    if (group) {
        CHECK(vq_shared_dc_close(&group) == -EBUSY && group);
        CHECK(vq_shared_dc_finish(&group, 1, &ticket) == 0);
        CHECK(vq_shared_dc_sample(group, 0, &views[0]) == -EBUSY);
    }
    else
        CHECK(pvr_scene_finish_tracked(&ticket) == 0);
    CHECK(ticket.target == rtt->vram);
    CHECK(pvr_render_ticket_wait(&ticket, PVR_RENDER_STAGE_COMPLETE, 1000) == 0);
    if (group)
        CHECK(vq_shared_dc_retire(group) == 0);
    /* The Flycast OpenGL readback can trail the guest IRQ. This is a
       capture-only synchronization window, not a lifetime rule. The
       swapped-image control below still checks that the image is fresh. */
    vid_waitvbl();
    vid_waitvbl();
    CHECK(pvr_txr_surface_readback(rtt, result, sizeof(actual)) == 0);
}

int main(void) {
    pvr_txr_surface_t private[2], rtt;
    vid_set_mode(DM_640x480, PM_RGB565);
    CHECK(pvr_init_defaults() == 0);
    pvr_set_bg_color(0, 0, 0);
    vq_shared_dc_t *owner = NULL;
    CHECK(vq_shared_dc_open_packed(&owner, &asset) == 0);
    size_t reserved = vq_shared_dc_reserved_bytes(owner);
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(pvr_txr_surface_alloc_vq(&private[i], SIDE, SIDE,
            PVR_TXR_SURFACE_RGB565, ENTRIES, false) == 0);
        CHECK(pvr_txr_surface_upload(&private[i], control[i], sizeof(control[i]),
            PVR_TXR_TRANSFER_CPU) == 0);
    }
    CHECK(pvr_txr_surface_alloc(&rtt, RTT_W, RTT_H,
        PVR_TXR_SURFACE_RGB565, PVR_TXR_SURFACE_LINEAR, false) == 0);
    const pvr_filter_mode_t filters[] = {PVR_FILTER_NEAREST, PVR_FILTER_BILINEAR};
    const pvr_txr_surface_t swapped[] = {private[1], private[0]};
    /* Initialize the RTT path before collecting evidence. The installed
       emulator can return untouched VRAM on the first cold capture. */
    capture(&rtt, swapped, NULL, PVR_FILTER_NEAREST, actual);
    bool pass = true;
    for (unsigned f = 0; f < 2; ++f) {
        capture(&rtt, private, NULL, filters[f], expected);
        capture(&rtt, NULL, owner, filters[f], actual);
        unsigned different = 0, nonzero[2] = {0};
        for (unsigned y = 0; y < RTT_H; ++y)
            for (unsigned x = 0; x < SIDE; ++x) {
                unsigned p = y * RTT_W + x;
                different += expected[p] != expected[p + SIDE];
                nonzero[0] += expected[p] != 0;
                nonzero[1] += expected[p + SIDE] != 0;
            }
        size_t mismatches = 0;
        for (unsigned i = 0; i < RTT_W * RTT_H; ++i)
            mismatches += expected[i] != actual[i];
        printf("shared VQ %s: %zu differences / %u pixels, lit %u/%u, first %04x/%04x\n",
               f ? "bilinear" : "nearest", mismatches, RTT_W * RTT_H,
               lit(expected), lit(actual), expected[0], actual[0]);
        pass &= mismatches == 0 && different > 256 && nonzero[0] > 256 && nonzero[1] > 256;

        /* Place a different image in the same target, then produce
           the original image again. Equality alone cannot rule out
           stale readback from a reused target. */
        capture(&rtt, swapped, NULL, filters[f], actual);
        size_t changed = 0, wrong_order = 0;
        for (unsigned y = 0; y < RTT_H; ++y)
            for (unsigned x = 0; x < RTT_W; ++x) {
                unsigned row = y * RTT_W;
                changed += actual[row + x] != expected[row + x];
                wrong_order += actual[row + x] != expected[row + (x ^ SIDE)];
            }
        capture(&rtt, NULL, owner, filters[f], actual);
        bool recovered = !memcmp(expected, actual, sizeof(actual));
        printf("shared VQ stale-read control: %zu changed, %zu wrong order, recovery %s\n",
               changed, wrong_order, recovered ? "exact" : "different");
        pass &= changed > 512 && !wrong_order && recovered;
    }
    pvr_txr_surface_release(&rtt);
    for (unsigned i = 0; i < 2; ++i)
        pvr_txr_surface_release(&private[i]);
    CHECK(vq_shared_dc_close(&owner) == 0 && !owner);
    CHECK(pvr_shutdown() == 0);
    printf("shared VQ %s (payload %u, reserved %zu)\n", pass ? "PASS" : "FAIL", SHARED, reserved);
    fflush(stdout);
    vid_set_mode(DM_640x480, PM_RGB565);
    vid_clear(0, 0, 0);
    bfont_draw_str(vram_s + 208 * 640 + 32, 640, 1,
                   pass ? "Shared VQ: PASS - nearest and bilinear" : "Shared VQ: FAIL - see serial output");
    bfont_draw_str(vram_s + 246 * 640 + 32, 640, 1, "Press START to exit");
    for (;;) {
        maple_device_t *device = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
        cont_state_t *pad = device ? maple_dev_status(device) : NULL;
        if (pad && (pad->buttons & CONT_START))
            break;
        thd_sleep(20);
    }
    return pass ? 0 : 1;
}

/* Copyright (C) 2026 Joseph Black */
/* Resident animation on a game-owned clock. Two independently retired slots. */
#include <kos.h>
#include <kosdec/san_player.h>
#include <errno.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>

static _Alignas(32) uint8_t opaque[8192], translucent[8192];

static int run(const struct kosdec_san *clip, struct kosdec_san_slot slots[2]) {
    uint64_t tick = 0, last = timer_us_gettime64(), elapsed = 0;
    bool paused = false, pressed = false;
    for(;;) {
        maple_device_t *pad = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
        const cont_state_t *input = pad ? maple_dev_status(pad) : NULL;
        if(input && (input->buttons & CONT_START))
            return 0;
        uint64_t now = timer_us_gettime64();
        if(!paused)
            elapsed += now - last;
        last = now;
        bool down = input && (input->buttons & CONT_A);
        if(down && !pressed)
            paused = !paused;
        pressed = down;

        struct kosdec_san_slot *slot;
        int rc = kosdec_san_update(clip, tick, PVR_IMAGE_LOOP, slots, 2, &slot);
        if(rc == EAGAIN) {
            thd_pass();
            continue;
        }
        if(rc || pvr_wait_ready() < 0)
            return 1;
        /* Inset by half a texel so bilinear samples stay inside compact rows. */
        pvr_image_point_t points[8];
        uint32_t tint = clip->blend == KOSDEC_SAN_TRANSLUCENT ? 0x90ffffff : 0xffffffff;
        for(unsigned i = 0; i < 2; ++i)
            pvr_image_rect(points + i*4, 16 + 320*i, 128, 288, 224, 1,
                0.5f, 0.5f, clip->width-1, clip->height-1, tint, 0);
        points[4].y -= 40;
        points[7].x -= 48;
        points[6].argb = tint & 0xff80c0ff;
        pvr_scene_begin();
        rc = kosdec_san_draw(slot, 0, PVR_FILTER_BILINEAR, points, 2, NULL);
        pvr_render_ticket_t ticket;
        if(pvr_scene_finish_tracked(&ticket) < 0 ||
           kosdec_san_submitted(slots, 2, &ticket))
            return 2;
        if(rc)
            return 1;
        tick = elapsed / 125000; /* 8 pictures per second */
    }
}

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "/cd/ANIM.SAN";
    const pvr_init_params_t params = {
        .opb_sizes = {PVR_BINSIZE_16, 0, PVR_BINSIZE_16, 0, 0},
        .vertex_buf_size = 256 * 1024, .dma_enabled = 1, .autosort_disabled = 1,
        .opb_overflow_count = 1
    };
    struct kosdec_san clip;
    struct kosdec_san_slot slots[2] = {0};
    pvr_txr_surface_t colors[2] = {0}, masks[2] = {0};
    FILE *f = fopen(path, "rb");
    if(!f)
        return 1;
    long n = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
    rewind(f);
    void *bytes = n > 0 ? memalign(32, n) : NULL;
    size_t got = bytes ? fread(bytes, 1, n, f) : 0;
    fclose(f);
    if(!bytes || got != (size_t)n || kosdec_san_open(&clip, bytes, got) || pvr_init(&params)) {
        free(bytes);
        return 1;
    }
    int result = 1;
    unsigned w = pvr_image_extent(clip.width), h = pvr_image_extent(clip.height);
    bool compact = w != clip.width || h != clip.height;
    if(pvr_set_vertbuf_checked(PVR_LIST_OP_POLY, opaque, sizeof(opaque), NULL) ||
       pvr_set_vertbuf_checked(PVR_LIST_TR_POLY, translucent, sizeof(translucent), NULL))
        goto done;
    if(clip.mask_bytes) {
        pvr_set_pal_format(PVR_PAL_ARGB8888);
        if(kosdec_san_palette(0))
            goto done;
    }
    for(unsigned i = 0; i < 2; ++i) {
        if(pvr_txr_surface_alloc(&colors[i], clip.width, clip.height, PVR_TXR_SURFACE_YUV422,
                compact ? PVR_TXR_SURFACE_STRIDE : PVR_TXR_SURFACE_LINEAR, false))
            goto done;
        slots[i].color = &colors[i];
        if(clip.mask_bytes) {
            if(pvr_txr_surface_alloc(&masks[i], w, h, PVR_TXR_SURFACE_PAL8BPP,
                                      PVR_TXR_SURFACE_TWIDDLED, false))
                goto done;
            slots[i].mask = &masks[i];
        }
    }
    if(compact)
        pvr_txr_set_stride(clip.width);
    result = run(&clip, slots);
    if(result == 2)
        goto uncertain;
    int rc;
    while((rc = kosdec_san_drain(slots, 2)) == EBUSY)
        thd_pass();
    if(rc)
        goto uncertain;
done:
    for(unsigned i = 0; i < 2; ++i) {
        if(slots[i].mask)
            pvr_txr_surface_release(&masks[i]);
        if(slots[i].color)
            pvr_txr_surface_release(&colors[i]);
    }
    pvr_shutdown();
    free(bytes);
    return result;
uncertain:
    puts("Cannot confirm retirement. Retaining surfaces until reset.");
    for(;;)
        thd_sleep(1000);
}

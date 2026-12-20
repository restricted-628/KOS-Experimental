/* KOS Experimental. Shared by Andy Barajas and Ruslan Rostovtsev's
   planar YUV examples. Both inputs have 512 x 512 luma samples. */
#ifndef EXAMPLE_PLANAR_H
#define EXAMPLE_PLANAR_H

#include <kos.h>
#include <errno.h>
#include <malloc.h>
#include <stdlib.h>
#include <stdalign.h>
#include <stdio.h>
#include <string.h>

enum { SIDE = 512, PIXELS = SIDE * SIDE };

/* Each hardware macroblock contains four 8x8 luma tiles. 420 shares one
   pair of chroma tiles. 422 supplies a pair for each half of the block. */
static uint8_t *tile(uint8_t *out, const uint8_t *in, size_t stride) {
    for(unsigned row = 0; row < 8; ++row)
        memcpy(out + row * 8, in + row * stride, 8);
    return out + 64;
}

static void pack(uint8_t *out, const uint8_t *y, pvr_txr_yuv_format_t format) {
    unsigned halves = format == PVR_TXR_YUV420 ? 1 : 2;
    const uint8_t *u = y + PIXELS;
    const uint8_t *v = u + halves * PIXELS / 4;
    for(unsigned top = 0; top < SIDE; top += 16) {
        for(unsigned left = 0; left < SIDE; left += 16) {
            for(unsigned h = 0; h < halves; ++h) {
                unsigned uv = (top * halves / 2 + 8 * h) * (SIDE / 2) + left / 2;
                out = tile(out, u + uv, SIDE / 2);
                out = tile(out, v + uv, SIDE / 2);
                for(unsigned row = 0; row < 16 / halves; row += 8) {
                    const uint8_t *src = y + (top + 8 * h + row) * SIDE + left;
                    out = tile(out, src, SIDE);
                    out = tile(out, src + 8, SIDE);
                }
            }
        }
    }
}

static int display(pvr_ptr_t texture) {
    pvr_poly_cxt_t context;
    pvr_poly_hdr_t header;
    pvr_render_ticket_t ticket;
    alignas(32) pvr_vertex_t strip[4] = {0};

    pvr_poly_cxt_txr(&context, PVR_LIST_OP_POLY,
                     PVR_TXRFMT_YUV422 | PVR_TXRFMT_NONTWIDDLED,
                     SIDE, SIDE, texture, PVR_FILTER_BILINEAR);
    context.gen.culling = PVR_CULLING_NONE;
    pvr_poly_compile(&header, &context);
    for(unsigned i = 0; i < 4; ++i) {
        strip[i].flags = i == 3 ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
        strip[i].u = i / 2;
        strip[i].v = i % 2;
        strip[i].x = strip[i].u * vid_mode->width;
        strip[i].y = strip[i].v * vid_mode->height;
        strip[i].z = 1;
        strip[i].argb = 0xffffffff;
    }

    if(pvr_wait_ready() < 0)
        return -1;
    pvr_scene_begin();
    if(pvr_list_begin(PVR_LIST_OP_POLY) < 0) {
        pvr_scene_finish();
        return -1;
    }
    int failed = pvr_prim(&header, sizeof(header)) < 0 ||
                 pvr_prim(strip, sizeof(strip)) < 0;
    int closed = pvr_list_finish();
    if(pvr_scene_finish_tracked(&ticket) < 0 || closed < 0 || failed)
        return -1;
    return pvr_render_ticket_wait(&ticket, PVR_RENDER_STAGE_DISPLAYED, 2000);
}

static int show_planar(const char *path, pvr_txr_yuv_format_t format, bool cpu422) {
    pvr_txr_surface_t surface;
    pvr_txr_request_t *request;
    pvr_txr_request_status_t status;
    void *planes = NULL, *blocks = NULL;
    size_t bytes;
    int result = 1;

    if(pvr_init_defaults() < 0)
        return 1;
    if(pvr_txr_surface_alloc(&surface, SIDE, SIDE, PVR_TXR_SURFACE_YUV422,
                             PVR_TXR_SURFACE_LINEAR, false) < 0)
        goto shutdown;
    if(pvr_txr_surface_yuv_input_size(&surface, format, &bytes) < 0)
        goto release;
    ssize_t length = fs_load(path, &planes);
    if(length < 0 || (size_t)length != bytes) {
        printf("Expected %lu bytes in %s\n", (unsigned long)bytes, path);
        goto release;
    }
    blocks = memalign(32, bytes);
    if(!blocks)
        goto release;
    if(cpu422) {
        /* Flycast builds without the 512-byte converter can still sample
           the same full-resolution chroma using a linear UYVY texture. */
        const uint8_t *y = planes, *u = y + PIXELS, *v = u + PIXELS / 2;
        uint8_t *out = blocks;
        if(format != PVR_TXR_YUV422)
            goto release;
        for(unsigned i = 0; i < PIXELS / 2; ++i) {
            *out++ = u[i];
            *out++ = y[2 * i];
            *out++ = v[i];
            *out++ = y[2 * i + 1];
        }
        if(pvr_txr_surface_upload(&surface, blocks, bytes, PVR_TXR_TRANSFER_SQ) < 0)
            goto release;
        puts("CPU packed 4:2:2, uploaded with store queues");
    }
    else {
        pack(blocks, planes, format);
        free(planes);
        planes = NULL;

        uint64_t start = timer_us_gettime64();
        if(pvr_txr_surface_yuv_upload_async(&surface, format, blocks, bytes, &request) < 0)
            goto release;
        /* Keep the source until DMA finishes. A timeout alone never
           releases a buffer. Conversion has its own completion interrupt. */
        int rc;
        do {
            rc = pvr_txr_request_wait(request, 2000, &status);
            if(rc == 0 || errno != ETIMEDOUT)
                break;
            if(pvr_txr_request_get_status(request, &status) < 0)
                return 1;
            if(status.state == PVR_TXR_REQUEST_CONVERTING) {
                /* DMA has retired. Shut down this example's PVR to cancel
                   the stalled converter. Shutdown also resets VRAM. */
                if(pvr_shutdown() < 0 || pvr_txr_request_destroy(request) < 0)
                    return 1;
                free(blocks);
                puts("YUV conversion timed out after DMA");
                if(format == PVR_TXR_YUV422)
                    puts("For Flycast, build and run yuv422-cpu.elf");
                return 1;
            }
        } while(true);
        if(rc < 0)
            perror("YUV upload");
        if(pvr_txr_request_destroy(request) < 0) {
            perror("YUV request still owned");
            return 1;
        }
        if(rc < 0 || status.completed_macroblocks != PIXELS / 256)
            goto release;
        printf("%s converted %lu blocks in %lu us\n", path,
               (unsigned long)status.completed_macroblocks,
               (unsigned long)(timer_us_gettime64() - start));
    }

    if(display(surface.vram) < 0)
        goto release;
    puts("YUV frame displayed. Press any button to exit.");
    for(;;) {
        cont_snapshot_t pad;
        vid_waitvbl();
        maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
        if(dev && cont_get_snapshot(dev, &pad) == 0 && pad.state.buttons)
            break;
    }
    result = 0;

release:
    free(planes);
    free(blocks);
    if(pvr_wait_render_done() == 0)
        pvr_txr_surface_release(&surface);
    else
        result = 1;
shutdown:
    if(pvr_shutdown() < 0)
        result = 1;
    return result;
}

#endif

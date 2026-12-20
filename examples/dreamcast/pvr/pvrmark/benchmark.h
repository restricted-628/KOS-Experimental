/* KOS Experimental
   Shared workload for the three PVRMark submission examples.
   Based on the original benchmarks by Megan Potter and Falco Girgis.
*/
#ifndef EXAMPLE_PVRMARK_H
#define EXAMPLE_PVRMARK_H

#include <kos.h>
#include <libpvr.h>
#include <dc/sh4zam.h>
#include <stdalign.h>
#include <stdio.h>

enum { SEGMENTS = 32, ROW = (SEGMENTS + 1) * 2, MAX_RINGS = 64, FRAMES = 60 };
typedef int (*submit_fn)(const pvr_vertex_t *vertices, unsigned rings);
static alignas(32) pvr_vertex_t mesh[MAX_RINGS * ROW];

/* Every backend sees the same subdivided annulus. Generate it outside the
   measured interval. One turn is 65536 units, including wrap at the seam. */
static void build_rings(unsigned rings) {
    float step = vid_mode->height * 0.36f / rings;
    for(unsigned i = 0; i <= SEGMENTS; ++i) {
        shz_sincos_t dir = shz_sincosu16((uint16_t)(i * (65536 / SEGMENTS)));
        for(unsigned ring = 0; ring < rings; ++ring) {
            for(unsigned edge = 0; edge < 2; ++edge) {
                float r = vid_mode->height * 0.08f + step * (ring + edge);
                mesh[ring * ROW + 2 * i + edge] = (pvr_vertex_t) {
                    .flags = i == SEGMENTS && edge ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX,
                    .x = vid_mode->width * 0.5f + dir.cos * r,
                    .y = vid_mode->height * 0.5f + dir.sin * r,
                    .z = 1.0f,
                    .argb = edge ? 0xffffb340 : 0xff1658bd
                };
            }
        }
    }
}

static int measure(const pvr_material_t *material, unsigned rings,
                   const char *name, submit_fn submit, unsigned vertices) {
    uint64_t start = 0, submit_us = 0;
    build_rings(rings);

    /* Use one warm-up and wait for display only at the interval boundaries.
       Time vertex submission separately from presentation and frame pacing. */
    for(unsigned frame = 0; frame <= FRAMES; ++frame) {
        maple_device_t *pad = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
        cont_snapshot_t input;
        if(pad && cont_get_snapshot(pad, &input) == 0 &&
           (input.state.buttons & CONT_START))
            return 1;

        if(pvr_wait_ready() < 0)
            return -1;
        pvr_scene_begin();
        if(pvr_list_begin(PVR_LIST_OP_POLY) < 0) {
            pvr_scene_finish();
            return -1;
        }
        int rc = pvr_material_submit(material);
        uint64_t before = timer_us_gettime64();
        if(rc == 0)
            rc = submit(mesh, rings);
        if(frame)
            submit_us += timer_us_gettime64() - before;

        pvr_render_ticket_t ticket;
        int closed = pvr_list_finish();
        if(pvr_scene_finish_tracked(&ticket) < 0 || closed < 0 || rc < 0)
            return -1;
        if(frame == 0 || frame == FRAMES) {
            if(pvr_render_ticket_wait(&ticket, PVR_RENDER_STAGE_DISPLAYED, 2000) < 0)
                return -1;
            if(!frame)
                start = timer_us_gettime64();
        }
    }

    uint64_t elapsed = timer_us_gettime64() - start;
    if(!elapsed)
        return -1;
    printf("PVRMark %s triangles/frame=%u vertex_bytes/frame=%lu "
           "submit_us/frame=%.1f fps=%.2f\n", name, rings * SEGMENTS * 2,
           (unsigned long)(rings * vertices * sizeof(pvr_vertex_t)),
           (double)submit_us / FRAMES, FRAMES * 1000000.0 / elapsed);
    return 0;
}

static int benchmark(const char *name, submit_fn submit, unsigned vertices) {
    pvr_init_params_t params = {
        .opb_sizes = { PVR_BINSIZE_32 },
        .vertex_buf_size = 1024 * 1024
    };
    pvr_poly_cxt_t context;
    pvr_material_t material;
    if(pvr_init(&params) < 0)
        return 1;
    pvr_poly_cxt_col(&context, PVR_LIST_OP_POLY);
    context.gen.culling = PVR_CULLING_NONE;
    context.gen.shading = PVR_SHADE_GOURAUD;
    int rc = pvr_material_compile_polygon(&material, &context, 0);
    for(unsigned rings = 4; rc == 0 && rings <= MAX_RINGS; rings *= 2)
        rc = measure(&material, rings, name, submit, vertices);
    int drained = pvr_wait_render_done();
    int stopped = pvr_shutdown();
    if(rc < 0 || drained < 0 || stopped < 0) {
        puts("PVRMark failed");
        return 1;
    }
    puts(rc ? "PVRMark stopped" : "PVRMark complete");
    return 0;
}

#endif

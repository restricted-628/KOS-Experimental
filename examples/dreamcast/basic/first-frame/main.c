/* KOS Experimental
   First frame with SH4ZAM, libPVR and a Maple snapshot.
*/

#include <kos.h>
#include <dc/sh4zam.h>
#include <libpvr.h>
#include <stdalign.h>
#include <stdio.h>

KOS_INIT_FLAGS(INIT_DEFAULT);

/* The angle wraps once per 65536 units. Four vertices form one blade. */
static pvr_vertex_t point(uint16_t angle, float radius, uint32_t color) {
    shz_sincos_t direction = shz_sincosu16(angle);

    return (pvr_vertex_t) {
        .flags = PVR_CMD_VERTEX,
        .x = vid_mode->width * 0.5f + radius * direction.cos,
        .y = vid_mode->height * 0.5f + radius * direction.sin,
        .z = 1.0f,
        .argb = color
    };
}

static int draw(const pvr_material_t *material, uint16_t phase) {
    alignas(32) pvr_vertex_t blades[16 * 4];
    pvr_geometry_sink_t sink;
    float scale = vid_mode->height * 0.01f;

    for(unsigned i = 0; i < 16; ++i) {
        uint16_t angle = phase + i * 4096;
        uint32_t tip = i % 4 == 0 ? 0xffffb548 : 0xff42ead5;
        float radius = (i % 4 == 0 ? 38.0f : 32.0f) * scale;
        pvr_vertex_t *v = &blades[i * 4];

        v[0] = point(angle,        12 * scale, 0xff204e94);
        v[1] = point(angle + 2800, 12 * scale, 0xff538aff);
        v[2] = point(angle + 2100, radius, tip);
        v[3] = point(angle + 4500, radius, 0xfffff6dc);
        v[3].flags = PVR_CMD_VERTEX_EOL;
    }

    if(pvr_geometry_sink_init_current(&sink) < 0 ||
       pvr_material_submit(material) < 0)
        return -1;

    return pvr_geometry_sink_emit(&sink, blades, 16 * 4);
}

static int run(const pvr_material_t *material) {
    uint64_t last = timer_ms_gettime64();
    uint16_t phase = 0;
    bool first = true;

    for(;;) {
        maple_device_t *pad = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
        cont_snapshot_t sample;
        uint32_t buttons = 0;

        if(pad && cont_get_snapshot(pad, &sample) == 0)
            buttons = sample.state.buttons;
        if(buttons & CONT_START)
            return 0;

        uint64_t now = timer_ms_gettime64();
        if(!(buttons & CONT_A))
            phase += (uint16_t)((now - last) * 16);
        last = now;

        if(pvr_wait_ready() < 0)
            return -1;
        pvr_scene_begin();
        if(pvr_list_begin(PVR_LIST_OP_POLY) < 0) {
            pvr_scene_finish();
            return -1;
        }

        int emitted = draw(material, phase);
        int closed = pvr_list_finish();
        pvr_render_ticket_t ticket;
        if(pvr_scene_finish_tracked(&ticket) < 0 || closed < 0 || emitted < 0)
            return -1;

        /* Confirm presentation once, then let subsequent frames overlap. */
        if(first) {
            if(pvr_render_ticket_wait(&ticket, PVR_RENDER_STAGE_DISPLAYED,
                                      1000) < 0)
                return -1;
            puts("First frame displayed. Hold A to pause. START exits.");
            first = false;
        }
    }
}

int main(void) {
    pvr_poly_cxt_t context;
    pvr_material_t material;

    if(pvr_init_defaults() < 0)
        return 1;
    pvr_set_bg_color(0.025f, 0.045f, 0.12f);
    pvr_poly_cxt_col(&context, PVR_LIST_OP_POLY);
    context.gen.shading = PVR_SHADE_GOURAUD;
    context.gen.culling = PVR_CULLING_NONE;

    int rc = pvr_material_compile_polygon(&material, &context, 0);
    if(rc == 0)
        rc = run(&material);
    if(rc < 0)
        perror("First frame");
    int drained = pvr_wait_render_done();
    int stopped = pvr_shutdown();
    return rc < 0 || drained < 0 || stopped < 0;
}

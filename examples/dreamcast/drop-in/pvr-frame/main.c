/* Driver only: one opaque triangle, one presentation ticket. */
#include <kos.h>

KOS_INIT_FLAGS(INIT_DEFAULT);

static int triangle(void *header) {
    static const pvr_vertex_t vertices[] __attribute__((aligned(32))) = {
        {.flags=PVR_CMD_VERTEX, .x=320, .y=80, .z=1, .argb=0xffffab32},
        {.flags=PVR_CMD_VERTEX, .x=120, .y=400, .z=1, .argb=0xff35d3cf},
        {.flags=PVR_CMD_VERTEX_EOL, .x=520, .y=400, .z=1, .argb=0xff9562ff}
    };
    if(pvr_prim(header, sizeof(pvr_poly_hdr_t)))
        return -1;
    return pvr_prim(vertices, sizeof(vertices));
}

int main(void) {
    pvr_poly_cxt_t context;
    pvr_poly_hdr_t header __attribute__((aligned(32)));
    pvr_render_ticket_t ticket;
    const pvr_frame_draw_t frame = {.opaque = triangle, .data = &header};

    if(pvr_init_defaults())
        return 1;
    pvr_set_bg_color(0.03f, 0.06f, 0.12f);
    pvr_poly_cxt_col(&context, PVR_LIST_OP_POLY);
    context.gen.shading = PVR_SHADE_GOURAUD;
    context.gen.culling = PVR_CULLING_NONE;
    pvr_poly_compile(&header, &context);

    int rc = pvr_frame_submit(&frame, &ticket);
    if(rc < 0 || pvr_render_ticket_wait(&ticket, PVR_RENDER_STAGE_DISPLAYED, 1000))
        return 1;
    thd_sleep(3000);
    return pvr_shutdown() || rc;
}

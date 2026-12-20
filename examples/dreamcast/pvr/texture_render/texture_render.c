/* This program is a slight modification of the libdream/ta example program.
   The big difference in this program is that we add in a small bit of user
   input code, and that we support render-to-texture mode. */

#include <stdio.h>
#include <arch/timer.h>

#include <dc/pvr.h>
#include <dc/maple.h>
#include <dc/maple/controller.h>

/* A little test program -- creates six rainbow polygons and
   moves them around over a white background. */
typedef struct {
    float   x, y, z;
    float   dx, dy;
} polyplace_t;

polyplace_t polys[6] = {
    { 16.0f, 0.0f, 10.0f, 3.0f, 5.0f },
    { 624.0f, 0.0f, 12.0f, -3.0f, 7.0f },
    { 24.0f, 300.0f, 13.0f, 3.0f, -7.0f },
    { 0.0f, 16.0f, 16.0f, 5.0f, 3.0f },
    { 0.0f, 364.0f, 18.0f, 7.0f, -3.0f },
    { 480.0f, 24.0f, 19.0f, -7.0f, 3.0f },
};

/* Does one frame of polygon movement */
void move_polys(void) {
    int i;
    polyplace_t *p;

    for(i = 0; i < 6; i++) {
        p = polys + i;

        p->x += p->dx;

        if(p->x < 0 || p->x > 580.0f) {
            p->dx = -p->dx;
            p->x += p->dx;
        }

        p->y += p->dy;

        if(p->y < 0 || p->y > 420.0f) {
            p->dy = -p->dy;
            p->y += p->dy;
        }
    }
}

/* Sends one polygon's worth of data to the TA */
void draw_one_poly(polyplace_t *p) {
    /* Opaque Colored vertex */
    pvr_vertex_t vert;

    vert.flags = PVR_CMD_VERTEX;
    vert.x = p->x + 0.0f;
    vert.y = p->y + 240.0f;
    vert.z = p->z;
    vert.u = vert.v = 0.0f;
    vert.argb = 0xff0000ff;
    vert.oargb = 0;
    pvr_prim(&vert, sizeof(vert));

    vert.y = p->y + 0.0f;
    vert.argb = 0xff00ff00;
    pvr_prim(&vert, sizeof(vert));

    vert.x = p->x + 320.0f;
    vert.y = p->y + 240.0f;
    vert.argb = 0xff000000;
    pvr_prim(&vert, sizeof(vert));

    vert.flags = PVR_CMD_VERTEX_EOL;
    vert.y = p->y + 0.0f;
    vert.argb = 0xffff0000;
    pvr_prim(&vert, sizeof(vert));
}

/* Sends one polygon's worth of data to the TA */
void draw_one_textured_poly(polyplace_t *p) {
    /* Opaque Textured vertex */
    pvr_vertex_t vert;

    vert.flags = PVR_CMD_VERTEX;
    vert.x = p->x + 0.0f;
    vert.y = p->y + 240.0f;
    vert.z = p->z;
    vert.u = 0.0f;
    vert.v = 480.0f / 512.0f;
    vert.argb = 0xffffffff;
    vert.oargb = 0;
    pvr_prim(&vert, sizeof(vert));

    vert.y = p->y + 0.0f;
    vert.v = 0.0f;
    pvr_prim(&vert, sizeof(vert));

    vert.x = p->x + 320.0f;
    vert.y = p->y + 240.0f;
    vert.u = 640.0f / 1024.0f;
    vert.v = 480.0f / 512.0f;
    pvr_prim(&vert, sizeof(vert));

    vert.flags = PVR_CMD_VERTEX_EOL;
    vert.y = p->y + 0.0f;
    vert.v = 0.0f;
    pvr_prim(&vert, sizeof(vert));
}

int to_texture = 1;
pvr_ptr_t d_texture;

static int draw_frame(pvr_render_ticket_t *ticket) {
    pvr_poly_cxt_t  cxt;
    pvr_poly_hdr_t  poly;
    int i;

    pvr_poly_cxt_col(&cxt, PVR_LIST_OP_POLY);
    pvr_poly_compile(&poly, &cxt);

    if(pvr_wait_ready() < 0)
        return -1;
    if(!to_texture)
        pvr_scene_begin();
    else if(pvr_scene_begin_rtt(d_texture, 640, 480, 1024) < 0)
        return -1;

    /* Start opaque poly list */
    pvr_list_begin(PVR_LIST_OP_POLY);

    /* Send polygon header to the TA using store queues */
    pvr_prim(&poly, sizeof(poly));

    /* Draw all polygons */
    for(i = 0; i < 6; i++)
        draw_one_poly(polys + i);

    int closed = pvr_list_finish();
    if(pvr_scene_finish_tracked(ticket) < 0 || closed < 0)
        return -1;
    if(!to_texture)
        return 0;

    /* The texture can be sampled after render completion. Only a screen
       pass can reach DISPLAYED. */
    if(pvr_render_ticket_wait(ticket, PVR_RENDER_STAGE_COMPLETE, 2000) < 0 ||
       pvr_wait_ready() < 0)
        return -1;
    pvr_poly_hdr_t hdr;
    pvr_poly_cxt_txr(&cxt, PVR_LIST_OP_POLY,
                     PVR_TXRFMT_RGB565 | PVR_TXRFMT_NONTWIDDLED, 1024, 512,
                     d_texture, PVR_FILTER_NONE);
    pvr_poly_compile(&hdr, &cxt);

    pvr_scene_begin();

    /* Start opaque poly list */
    pvr_list_begin(PVR_LIST_OP_POLY);

    /* Send polygon header to the TA using store queues */
    pvr_prim(&hdr, sizeof(hdr));

    /* Draw all polygons */
    for(i = 0; i < 6; i++)
        draw_one_textured_poly(polys + i);

    closed = pvr_list_finish();
    return pvr_scene_finish_tracked(ticket) < 0 || closed < 0 ? -1 : 0;
}

/* Main program: init and loop drawing polygons */
pvr_init_params_t pvr_params = {
    { PVR_BINSIZE_16, PVR_BINSIZE_0, PVR_BINSIZE_0,
      PVR_BINSIZE_0, PVR_BINSIZE_0 },
    64 * 1024, 0, 0, 0, 0, 0
};

int main(void) {
    pvr_render_ticket_t ticket;
    uint32_t frames = 0, passes = 0;
    int result = 0;

    if(pvr_init(&pvr_params) < 0)
        return 1;
    d_texture = pvr_mem_malloc(1024 * 512 * 2);
    if(!d_texture) {
        pvr_shutdown();
        return 1;
    }
    pvr_set_bg_color(1.0f, 1.0f, 1.0f);
    puts("A: render through a texture. B: direct. START: report and exit.");
    uint64_t start = timer_ms_gettime64();
    for(;;) {
        cont_snapshot_t pad;
        maple_device_t *cont = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
        if(cont && cont_get_snapshot(cont, &pad) == 0) {
            if(pad.state.buttons & CONT_START)
                break;
            if(pad.pressed & CONT_A)
                to_texture = 1;
            else if(pad.pressed & CONT_B)
                to_texture = 0;
        }
        if(draw_frame(&ticket) < 0) {
            perror("render");
            result = 1;
            break;
        }
        passes += to_texture ? 2 : 1;
        ++frames;
        move_polys();
        if(frames == 60)
            puts("Submitted 60 screen frames");
    }

    if(!result && frames &&
       pvr_render_ticket_wait(&ticket, PVR_RENDER_STAGE_DISPLAYED, 2000) < 0)
        result = 1;
    uint64_t elapsed = timer_ms_gettime64() - start;
    if(!result && elapsed)
        printf("%lu screen frames, %lu passes, %.2f FPS\n",
               (unsigned long)frames, (unsigned long)passes, frames * 1000.0f / elapsed);
    if(pvr_wait_render_done() == 0)
        pvr_mem_free(d_texture);
    else
        result = 1;
    if(pvr_shutdown() < 0)
        result = 1;
    return result;
}

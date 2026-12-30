/* Offline OBJ conversion, one resident model, no scene globals in libPVR. */
#include <kos.h>
#include <libpvr.h>

KOS_INIT_FLAGS(INIT_DEFAULT);

extern const pvr_chunk_model_t gem;
static pvr_chunk_drawer_t drawer;
static pvr_chunk_model_view_t model;

static int draw(void *world) {
    return pvr_chunk_draw_model(&drawer, &model, world);
}

int main(void) {
    matrix_t world;
    const pvr_frame_draw_t frame = {.opaque = draw, .data = &world};
    pvr_render_ticket_t last = {0};

    if(pvr_chunk_model_open(&gem, &model) ||
       pvr_chunk_drawer_init(&drawer, vid_mode->width, vid_mode->height) ||
       pvr_init_defaults())
        return 1;
    pvr_set_bg_color(0.03f, 0.06f, 0.12f);

    int rc = 0;
    uint64_t start = timer_ms_gettime64();
    while(!rc) {
        uint64_t elapsed = timer_ms_gettime64() - start;
        if(elapsed >= 10000)
            break;
        mat_identity();
        mat_rotate_y((float)elapsed * 0.001f);
        mat_store(&world);
        rc = pvr_frame_submit(&frame, &last);
    }
    if(rc < 0 || (last.id && pvr_render_ticket_wait(&last, PVR_RENDER_STAGE_COMPLETE, 1000)))
        return 1;
    return pvr_shutdown() || rc;
}

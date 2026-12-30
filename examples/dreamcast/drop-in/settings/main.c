/* A controller-operated display setting. No mouse, keyboard or shell. */
#include <kos.h>
#include <dc/kui.h>
#include <kos/multiplayer.h>

KOS_INIT_FLAGS(INIT_DEFAULT);

static kui_control_t controls[] = {
    {KUI_LABEL,  {16, 12, 312, 20}, .text = "Left / Right: blue level"},
    {KUI_SLIDER, {16, 40, 312, 20}, .value = 4, .min = 0, .max = 10},
    {KUI_LABEL,  {16, 72, 312, 20}, .text = "START: exit"}
};

static kui_window_t panel = {
    .title = "Display", .rect = {148, 174, 344, 132},
    .controls = controls, .count = 3, .fixed = true
};

static int draw(kui_context_t *ui, conio_canvas_t *canvas,
                pvr_render_ticket_t *last) {
    if(pvr_wait_ready())
        return -1;
    pvr_set_bg_color(0.04f, 0.08f, controls[1].value * 0.1f);
    pvr_scene_begin();
    if(pvr_list_begin(PVR_LIST_TR_POLY))
        return -1;
    int started = conio_canvas_begin(canvas, 100.0f) == 0;
    if(started)
        kui_draw(ui, canvas);

    /* Even a partial draw can reference the atlas. Bind before reporting it. */
    int error = !started || conio_canvas_status(canvas);
    int list_error = pvr_list_finish();
    if(pvr_scene_finish_tracked(last))
        return -1;
    if(started && conio_canvas_bind(canvas, last))
        return -1;
    return error || list_error;
}

int main(void) {
    mp_session_t input;
    kui_context_t ui;
    pvr_render_ticket_t last = {0};
    pvr_init_params_t params = {
        .opb_sizes = {PVR_BINSIZE_16, 0, PVR_BINSIZE_32, 0, 0},
        .vertex_buf_size = 512 * 1024, .autosort_disabled = 1,
        .opb_overflow_count = 1
    };

    if(mp_init(&input, 1) || mp_join(&input, MP_LOCAL, 0) < 0 ||
       kui_init(&ui, 640, 480) || kui_show(&ui, &panel) || pvr_init(&params))
        return 1;

    int result = 1;
    conio_canvas_t *canvas = conio_canvas_create(640, 480);
    while(canvas) {
        mp_poll(&input);
        unsigned pressed = input.frame.players[0].pressed;
        if(pressed & CONT_START) {
            result = 0;
            break;
        }
        if(pressed & CONT_DPAD_LEFT)
            kui_key(&ui, CONIO_KEY_LEFT);
        if(pressed & CONT_DPAD_RIGHT)
            kui_key(&ui, CONIO_KEY_RIGHT);
        if(draw(&ui, canvas, &last))
            break;
    }

    kui_dismiss(&ui, &panel);
    if(last.id && pvr_render_ticket_wait(&last, PVR_RENDER_STAGE_COMPLETE, 2000))
        return 1;
    if(canvas && conio_canvas_destroy(canvas))
        return 1;
    return pvr_shutdown() ? 1 : result;
}

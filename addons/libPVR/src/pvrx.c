/* KallistiOS ##version##
   SH4DER PVRX compatibility for a single KOS scene producer. */
#include <kos.h>
#include <errno.h>
#include <sh4der/sh4der_pvrx.h>
#include <sh4der_tilecut.h>

static sh4der_pvrx_guard_t guard;
static pvr_render_ticket_t last;
static void (*on_begin)(void), (*on_finish)(void);
static int begin_wrap, finish_wrap;
static int wake_handle = -1, fault_handle = -1;
static sh4der_pvrx_ta_t errors;
static uint32_t switches;
static sh4der_tilecut_t *window;

static void wake(pvr_event_t event, uint32_t detail, void *arg) {
    (void)event;
    (void)detail;
    (void)arg;
    /* KOS already woke the render and ticket waiters. */
    thd_schedule(true);
}

static void fault(pvr_event_t event, uint32_t detail, void *arg) {
    pvr_pipeline_status_t status;
    (void)event;
    (void)arg;
    if(detail == PVR_FAULT_DMA_INCOMPLETE || pvr_get_pipeline_status(&status))
        return;

    const pvr_fault_status_t *f = &status.faults;
    sh4der_pvrx_ta_regs_t regs = {
        f->opb_position >> SH4DER_PVRX_OPB_POS_SHIFT, f->opb_initial,
        f->vertex_position, f->vertex_start
    };
    sh4der_pvrx_ta_count(&errors, &switches, f->last_event - ASIC_EVT_PVR_ISP_OUTOFMEM, &regs);
}

static int observe(int handle, int on, pvr_event_t event, pvr_event_callback_t cb) {
    if(handle >= 0)
        pvr_event_handler_remove(handle);
    return on ? pvr_event_handler_add(event, cb, NULL) : -1;
}

int sh4der_pvrx_wait_hook(int on) {
    wake_handle = observe(wake_handle, on, PVR_EVENT_RENDER_COMPLETE, wake);
    return wake_handle >= 0;
}

void sh4der_pvrx_ta_errors_hook(int on) {
    fault_handle = observe(fault_handle, on, PVR_EVENT_FAULT, fault);
}

void sh4der_pvrx_ta_errors(sh4der_pvrx_ta_t *out) {
    irq_disable_scoped();
    if(out)
        *out = errors;
}

unsigned long sh4der_pvrx_ta_opb_switches(void) {
    irq_disable_scoped();
    return switches;
}

void sh4der_pvrx_revision(uint32_t *core, uint32_t *bus) {
    pvr_get_revisions(core, bus);
}

void sh4der_tilecut_init(sh4der_tilecut_t *cut, unsigned cols, unsigned rows) {
    if(!cut)
        return;
    if(window == cut)
        window = NULL;
    *cut = (sh4der_tilecut_t){ .tw = cols, .th = rows, .need = SH4DER_TILECUT_TABLES };
}

unsigned sh4der_tilecut_find(sh4der_tilecut_t *cut) {
    pvr_pipeline_status_t status;
    if(!cut)
        return 0;
    cut->n = !pvr_get_pipeline_status(&status) && !status.vertex_dma_enabled &&
             cut->tw == (vid_mode->width + 31u) / 32u &&
             cut->th == (vid_mode->height + 31u) / 32u;
    return cut->n;
}

int sh4der_tilecut_begin(sh4der_tilecut_t *cut, unsigned cols, unsigned rows) {
    pvr_pipeline_status_t status;
    if(!cut || window || !cut->n || !cols || !rows || cols > cut->tw ||
       rows > cut->th || pvr_get_pipeline_status(&status) || status.scene_active ||
       status.vertex_dma_enabled)
        return 0;
    cut->cw = cols;
    cut->ch = rows;
    window = cut;
    return 1;
}

unsigned sh4der_tilecut_end(sh4der_tilecut_t *cut) {
    if(!window)
        return 0;
    if(window != cut)
        return 1;
    cut->pass_id = 0;
    window = NULL;
    return 0;
}

void sh4der_pvrx_scene_watch(void (*begun)(void), void (*finished)(void)) {
    on_begin = begun;
    on_finish = finished;
}

static void begun(void) {
    sh4der_pvrx_guard_begin(&guard);
    if(on_begin)
        on_begin();
}

static void finished(void) {
    sh4der_pvrx_guard_finish(&guard);
    if(on_finish)
        on_finish();
}

void sh4der_pvrx_scene_begin_noted(void) {
    begin_wrap = 1;
    begun();
}

void sh4der_pvrx_scene_noted(void) {
    finish_wrap = 1;
    finished();
}

int sh4der_pvrx_begin_wrapped(void) { return begin_wrap; }
int sh4der_pvrx_wrapped(void) { return finish_wrap; }

void sh4der_pvrx_scene_begun(void) {
    /* Legacy probes can call pvr_scene_begin_rtt directly and report
       their begin here. Restrict the next bank before the first list. */
    if(window) {
        pvr_pixel_clip_t pixels;
        if(!pvr_scene_get_pixel_clip(&pixels)) {
            pvr_user_clip_t tiles = { 0, 0, pixels.right / 32, pixels.bottom / 32 };
            if(tiles.right >= window->cw)
                tiles.right = window->cw - 1;
            if(tiles.bottom >= window->ch)
                tiles.bottom = window->ch - 1;
            pvr_scene_set_region(&tiles, false);
        }
    }
    if(!begin_wrap)
        begun();
}

void sh4der_pvrx_scene_begin(void) {
    pvr_scene_begin();
    if(!begin_wrap)
        begun();
}

int sh4der_pvrx_scene_begin_rtt(pvr_ptr_t target, uint32_t width, uint32_t height,
                                uint32_t stride) {
    if(pvr_scene_begin_rtt(target, width, height, stride) < 0)
        return -1;
    if(!window)
        pvr_scene_set_region(NULL, false);
    sh4der_pvrx_scene_begun();
    return 0;
}

int pvr_hacc_begin_rgb565(sh4der_tilecut_t *cut, pvr_ptr_t target, uint32_t width,
                           uint32_t height, uint32_t stride) {
    if(!cut || window != cut) {
        errno = EINVAL;
        return -1;
    }
    if(pvr_scene_begin_rtt_rgb565(target, width, height, stride, cut->cw, cut->ch))
        return -1;
    begun();
    return 0;
}

int pvr_hacc_finish_tracked(pvr_render_ticket_t *ticket) {
    if(pvr_scene_finish_tracked(ticket) < 0)
        return -1;
    last = *ticket;
    finished();
    return 0;
}

int sh4der_pvrx_scene_finish(void) {
    return pvr_hacc_finish_tracked(&last);
}

static int timed(uint64_t start, int result) {
    uint64_t elapsed = timer_us_gettime64() - start;
    sh4der_pvrx_guard_waited(&guard, elapsed > UINT32_MAX ? UINT32_MAX : elapsed, result);
    return result;
}

/* Native scenes can be interleaved without linker wrapping. Always ask
   the driver, even if a previous scene went outside the PVRX guard. */
static int between_scenes(pvr_pipeline_status_t *status) {
    if(pvr_get_pipeline_status(status))
        return -1;
    if(!status->scene_active)
        return 0;
    ++guard.misuse;
    errno = EBUSY;
    return SH4DER_PVRX_WAIT_MISUSE;
}

int sh4der_pvrx_wait_ready_poll(uint32_t timeout_us) {
    pvr_pipeline_status_t status;
    int result = between_scenes(&status);
    if(result)
        return result;
    uint64_t start = timer_us_gettime64();
    while(pvr_check_ready()) {
        if(timer_us_gettime64() - start >= timeout_us) {
            errno = ETIMEDOUT;
            return timed(start, -1);
        }
    }
    return timed(start, 0);
}

int sh4der_pvrx_wait_render_done_poll(uint32_t timeout_us) {
    (void)timeout_us;
    uint64_t start = timer_us_gettime64();
    return timed(start, pvr_wait_render_done());
}

int sh4der_pvrx_wait_idle(void) {
    pvr_pipeline_status_t status;
    int result = between_scenes(&status);
    if(result)
        return result;
    uint64_t start = timer_us_gettime64();
    if(last.id && last.id == status.queued_render_id)
        result = pvr_render_ticket_wait(&last, PVR_RENDER_STAGE_COMPLETE,
                                        SH4DER_PVRX_WAIT_US / 1000);
    else {
        result = pvr_wait_ready();
        if(!result)
            result = pvr_wait_render_done();
    }
    return timed(start, result);
}

unsigned long sh4der_pvrx_wait_timeouts(void) { return guard.timeouts; }
unsigned long sh4der_pvrx_wait_misuse(void) { return guard.misuse; }
const sh4der_pvrx_guard_t *sh4der_pvrx_guard(void) { return &guard; }

int sh4der_pvrx_frame_check(sh4der_pvrx_frame_t *frame) {
    return sh4der_pvrx_guard_frame(&guard, timer_us_gettime64(), frame);
}

static bool direct_header(const pvr_poly_hdr_t *hdr) {
    pvr_pipeline_status_t status;
    return hdr && sh4der_poly_hdr_ok((const uint32_t *)hdr) &&
           !(hdr->cmd & PVR_TA_CMD_TXRENABLE) && !pvr_get_pipeline_status(&status) &&
           status.scene_active && !status.vertex_dma_enabled &&
           status.open_list == (int)((hdr->cmd & PVR_TA_CMD_TYPE) >> 24);
}

int sh4der_pvrx_clip_set(const pvr_poly_hdr_t *dummy, unsigned x, unsigned y,
                         unsigned right, unsigned bottom) {
    float xyz[3][3];
    pvr_pixel_clip_t pixels;
    if(!direct_header(dummy) || x > right || y > bottom ||
       pvr_scene_get_pixel_clip(&pixels) || right > pixels.right / 32 || bottom > pixels.bottom / 32 ||
       !sh4der_pvrx_clip_dummy(xyz))
        return 0;

    /* Keep the offscreen triangle and clip together in one direct burst. */
    _Alignas(32) struct {
        pvr_poly_hdr_t header;
        pvr_vertex_t v[3];
        pvr_poly_hdr_t clip;
    } packet = { .header = *dummy };
    pvr_user_clip_t rect = { x, y, right, bottom };
    if(pvr_user_clip_compile(&packet.clip, (dummy->cmd >> 24) & 7, &rect))
        return 0;
    for(unsigned i = 0; i < 3; ++i) {
        packet.v[i].flags = i == 2 ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
        packet.v[i].x = xyz[i][0];
        packet.v[i].y = xyz[i][1];
        packet.v[i].z = xyz[i][2];
        packet.v[i].argb = 0xff000000;
    }
    return !pvr_prim(&packet, sizeof(packet));
}

void sh4der_pvrx_clear_hdr(pvr_poly_hdr_t *hdr, pvr_list_t list) {
    pvr_poly_cxt_t ctx;
    pvr_poly_cxt_col(&ctx, list);
    ctx.depth.write = PVR_DEPTHWRITE_DISABLE;
    ctx.depth.comparison = PVR_DEPTHCMP_ALWAYS;
    ctx.gen.alpha = PVR_ALPHA_ENABLE;
    ctx.gen.culling = PVR_CULLING_NONE;
    pvr_poly_compile(hdr, &ctx);
}

int sh4der_pvrx_clear(const pvr_poly_hdr_t *hdr, float x, float y,
                      float right, float bottom, uint32_t color) {
    if(!direct_header(hdr) || !sh4der_pvrx_clear_hdr_ok((const uint32_t *)hdr)) {
        sh4der_pvrx_guard_clear_bad(&guard);
        return 0;
    }
    _Alignas(32) struct {
        pvr_poly_hdr_t header;
        pvr_vertex_t v[4];
    } quad = { .header = *hdr };
    for(unsigned i = 0; i < 4; ++i) {
        quad.v[i].flags = i == 3 ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
        quad.v[i].x = i & 1 ? right : x;
        quad.v[i].y = i & 2 ? bottom : y;
        quad.v[i].z = SH4DER_PVRX_CLEAR_Z;
        quad.v[i].argb = color;
    }
    return !pvr_prim(&quad, sizeof(quad));
}

int sh4der_pvrx_over(float z, const char *who) {
    (void)who;
    if(sh4der_pvrx_over_ok(z))
        return 1;
    sh4der_pvrx_guard_clear_bad(&guard);
    return 0;
}

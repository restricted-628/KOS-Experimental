/* KallistiOS ##version## */
#include <dc/pvr_bank_frames.h>
#include <kos/thread.h>
#include <kos/worker_thread.h>
#include <kos/irq.h>
#include <errno.h>
#include <stdlib.h>

enum { FRAME_COUNT = 3 };

typedef struct frame_slot {
    ovl_bank_token_t token;
    pvr_bank_scene_t scene;
    pvr_bank_texture_t **pins;
    pvr_chunk_texture_binding_t *bindings;
} frame_slot_t;

struct pvr_bank_frames {
    kthread_t *owner;
    pvr_texture_heap_t heap;
    pvr_bank_t bank;
    ovl_bank_options_t loading;
    ovl_bank_group_t group;
    ovl_bank_t *pending, *old;
    frame_slot_t slots[FRAME_COUNT];
    size_t passes;
    kthread_worker_t *worker;
    bool reading, stop, ready;
    int read_error;
    bool owns_driver, compact, moving, closing, ticking, drawing, fault;
};

static int fail(int code) {
    errno = code;
    return -1;
}

/* Pending bank ownership transfers under IRQ exclusion. The worker only
   reads into pre-reserved destinations. No live scene, heap or PVR calls. */
static bool stopping(void *data) {
    pvr_bank_frames_t *f = data;
    irq_disable_scoped();
    return f->stop;
}

static void read_batch(void *data) {
    pvr_bank_frames_t *f = data;
    ovl_bank_t *bank;
    {
        irq_disable_scoped();
        if(!f->reading) return;
        bank = f->pending;
    }
    int status = ovl_bank_read_ahead(bank, stopping, f);
    irq_disable_scoped();
    f->read_error = status < 0 ? errno : 0;
    f->reading = false;
}

static void schedule(pvr_bank_frames_t *f) {
    if(!f->worker) return;
    {
        irq_disable_scoped();
        f->reading = true;
    }
    thd_worker_wakeup(f->worker);
}

static void dispose(pvr_bank_frames_t *f) {
    for(unsigned i = 0; i < FRAME_COUNT; ++i) {
        free(f->slots[i].pins);
        free(f->slots[i].bindings);
    }
    free(f->bank.records);
    free(f);
}

int pvr_bank_frames_open(pvr_bank_frames_t **out, const pvr_bank_frames_config_t *c) {
    if(!out || *out || !c || !c->layouts || !c->layout_count || !c->textures || !c->vram_bytes)
        return fail(EINVAL);
    if(thd_current && (thd_current->flags & THD_SERVICE_EXECUTOR)) return fail(EDEADLK);
    const pvr_bank_multipass_t *mp = c->multipass;
    if(mp && (!mp->count || mp->count > PVR_MULTIPASS_MAX_PASSES ||
       (!c->borrow_driver && (!mp->params || !mp->passes || mp->params->dma_enabled))))
        return fail(EINVAL);
    if(c->borrow_driver) {
        pvr_pipeline_status_t status;
        if(pvr_get_pipeline_status(&status) < 0) return -1;
        if(status.scene_active) return fail(EBUSY);
        if(status.vertex_dma_enabled) return fail(ENOTSUP);
    }
    pvr_bank_frames_t *f = calloc(1, sizeof(*f));
    if(!f) return -1;
    f->owner = thd_get_current();
    size_t n = c->textures;
    pvr_texture_heap_slot_t *slots = calloc(n, sizeof(*slots));
    f->bank = (pvr_bank_t){&f->heap, c->layouts, c->layout_count,
                           calloc(n, sizeof(*f->bank.records)), n};
    if(!slots || !f->bank.records) goto error;
    for(unsigned i = 0; i < FRAME_COUNT; ++i) {
        frame_slot_t *s = &f->slots[i];
        s->pins = calloc(n, sizeof(*s->pins));
        s->bindings = calloc(n, sizeof(*s->bindings));
        if(!s->pins || !s->bindings) goto error;
    }
    if(!c->manual_io) {
        static const kthread_attr_t attr = {.label = "[bank-read]", .stack_size = 16384};
        f->worker = thd_worker_create_ex(&attr, read_batch, f);
        if(!f->worker) goto error;
    }
    f->passes = mp ? mp->count : 0;
    if(!c->borrow_driver) {
        int rc = mp ? pvr_init_multipass_routed(mp->params, mp->passes, mp->count,
                                               mp->options, mp->routes) : pvr_init_defaults();
        if(rc < 0) goto error;
        f->owns_driver = true;
        pvr_set_pal_format(PVR_PAL_ARGB8888);
    }
    if(pvr_texture_heap_open(&f->heap, c->vram_bytes, slots, n) < 0) goto error;
    f->loading = c->loading;
    f->loading.textures = pvr_bank_target(&f->bank);
    f->compact = c->compact;
    *out = f;
    return 0;
error:
    {
        int saved = errno;
        if(f->worker) thd_worker_destroy(f->worker);
        if(f->owns_driver) pvr_shutdown();
        free(slots);
        dispose(f);
        return fail(saved);
    }
}

/* Only submitted scenes can block a move. The current update has a live
   bank token but no scene yet, and must keep it until its own submission. */
static int drain_submitted(pvr_bank_frames_t *f) {
    int retired = 0;
    for(unsigned i = 0; i < FRAME_COUNT; ++i) {
        frame_slot_t *s = &f->slots[i];
        if(!s->scene.submitted) continue;
        if(pvr_render_ticket_wait(&s->scene.ticket, PVR_RENDER_STAGE_COMPLETE, 2000) < 0 ||
           pvr_bank_scene_retire(&s->scene) < 0 || ovl_bank_release(&s->token) < 0)
            return -1;
        ++retired;
    }
    return retired;
}

static int make_room(pvr_bank_frames_t *f) {
    int moves = 0;
    for(;;) {
        int rc = pvr_bank_compact_step(&f->bank);
        if(rc < 0) return -1;
        if(rc) {
            ++moves;
            continue;
        }
        if(!f->heap.compact_deferred) return moves;
        int released = drain_submitted(f);
        if(released < 0) return -1;
        if(!released) return moves;
    }
}

int pvr_bank_frames_load(pvr_bank_frames_t *f, const char *path,
                         const ovl_bank_catalog_t *catalog) {
    if(!f || f->owner != thd_get_current() || f->closing || f->fault) return fail(EINVAL);
    if(f->old || f->pending || f->drawing) return fail(EBUSY);
    f->heap.fragmented = false;
    if(ovl_bank_prepare_async(&f->pending, path, catalog, &f->loading) < 0) {
        if(errno != ENOSPC || !f->compact || !f->heap.fragmented || f->pending) goto failed;
        int moves = make_room(f);
        if(moves < 0) return -1;
        if(!moves) return fail(ENOSPC);
        if(ovl_bank_prepare_async(&f->pending, path, catalog, &f->loading) < 0) goto failed;
    }
    schedule(f);
    return 0;
failed:
    f->old = f->pending;
    f->pending = NULL;
    return -1;
}

static int collect(pvr_bank_frames_t *f, frame_slot_t **available) {
    for(unsigned i = 0; i < FRAME_COUNT; ++i) {
        frame_slot_t *s = &f->slots[i];
        size_t held = s->scene.count;
        if(s->scene.owner && pvr_bank_scene_retire(&s->scene) < 0) {
            if(errno == EAGAIN) continue;
            return -1;
        }
        if(s->token.bank && ovl_bank_release(&s->token) < 0) return -1;
        /* An overlapping frame may still hold every one of these pins.
           Avoid another heap scan until a physical pin actually drops. */
        if(f->compact && f->heap.compact_deferred && !f->moving) {
            for(size_t j = 0; j < held; ++j) {
                if(!s->pins[j]->pinned) {
                    f->moving = true;
                    break;
                }
            }
        }
        *available = s;
    }
    if(f->old) {
        if(!ovl_bank_retire(&f->old))
            f->moving = f->compact;
        else if(errno != EBUSY && errno != EAGAIN)
            return -1;
    }
    return 0;
}

static int pump(pvr_bank_frames_t *f) {
    if(!f->pending || f->ready) return f->ready;
    int error;
    {
        irq_disable_scoped();
        if(f->reading) return 0;
        error = f->read_error;
        f->read_error = 0;
    }
    int rc = error ? fail(error) : ovl_bank_poll(f->pending);
    if(rc < 0) {
        f->old = f->pending;
        f->pending = NULL;
        return -1;
    }
    if(rc) f->ready = true;
    else schedule(f);
    return rc;
}

int pvr_bank_frames_pump(pvr_bank_frames_t *f) {
    if(!f || f->owner != thd_get_current() || f->fault || f->closing) return fail(EINVAL);
    if(f->ticking) return fail(EBUSY);
    f->ticking = true;
    frame_slot_t *unused = NULL;
    int rc = collect(f, &unused) < 0 ? -1 : pump(f);
    f->ticking = false;
    return rc;
}

static int advance(pvr_bank_frames_t *f) {
    int ready = pump(f);
    if(ready < 0) return -1;
    if(ready) {
        ovl_bank_t *old = f->group.active;
        if(ovl_bank_activate(&f->group, f->pending) < 0) return -1;
        f->old = old;
        f->pending = NULL;
        f->ready = false;
    }
    if(f->moving) {
        int moved = pvr_bank_compact_step(&f->bank);
        if(moved < 0) return -1;
        f->moving = moved != 0;
    }
    return 0;
}

typedef struct drawing {
    frame_slot_t *slot;
    pvr_bank_frame_t frame;
    bool entered;
} drawing_t;

static int draw(drawing_t *d, pvr_bank_draw_fn fn) {
    d->entered = true;
    return fn(d->frame.data, &d->slot->token, d->frame.count ? &d->slot->scene.table : NULL);
}

static int opaque(void *data) {
    drawing_t *d = data;
    return draw(d, d->frame.opaque);
}

static int punch(void *data) {
    drawing_t *d = data;
    return draw(d, d->frame.punch_through);
}

static int translucent(void *data) {
    drawing_t *d = data;
    return draw(d, d->frame.translucent);
}

/* Palette RAM is global. Only an actual conflict can serialize frames.
   Never repeat the game's update while waiting for a palette change. */
static int bind_frame(pvr_bank_frames_t *f, frame_slot_t *s, const pvr_bank_frame_t *frame) {
    if(!pvr_bank_scene_begin(&s->scene, &f->bank, &s->token, frame->ids,
                             frame->count, s->pins, s->bindings)) return 0;
    if(errno != EBUSY) return -1;
    int retired = drain_submitted(f);
    if(retired < 0) return -1;
    if(!retired) return fail(EBUSY);
    return pvr_bank_scene_begin(&s->scene, &f->bank, &s->token, frame->ids,
                                frame->count, s->pins, s->bindings);
}

static int draw_pass(void *data, size_t pass, pvr_list_t list) {
    drawing_t *d = data;
    d->entered = true;
    return d->frame.draw_pass(d->frame.data, &d->slot->token,
        d->frame.count ? &d->slot->scene.table : NULL, pass, list);
}

static int submit(pvr_bank_frames_t *f, frame_slot_t *s, pvr_bank_update_fn update, void *data) {
    if(ovl_bank_acquire(&f->group, &s->token) < 0) return -1;
    drawing_t d = {.slot = s};
    pvr_bank_frame_t *frame = &d.frame;
    int result = update(data, &s->token, frame);
    if(result <= 0) goto unused;
    if(f->passes ? (!frame->draw_pass || frame->opaque || frame->punch_through ||
                    frame->translucent) : frame->draw_pass != NULL) {
        result = fail(EINVAL);
        goto unused;
    }
    if(frame->count) {
        if(bind_frame(f, s, frame) < 0) {
            result = -1;
            goto unused;
        }
    }
    else {
        /* Even a textureless frame can reference other bank resources. */
        s->scene = (pvr_bank_scene_t){.self = &s->scene, .owner = &f->bank};
    }
    pvr_frame_draw_t lists = {frame->opaque ? opaque : NULL,
        frame->punch_through ? punch : NULL, frame->translucent ? translucent : NULL, &d};
    pvr_render_ticket_t ticket;
    f->drawing = true;
    result = f->passes ? pvr_frame_submit_passes(frame->masks, f->passes, draw_pass, &d, &ticket)
                       : pvr_frame_submit(&lists, &ticket);
    f->drawing = false;
    if(result < 0 && !d.entered) goto unused;
    if(result < 0 || pvr_bank_scene_track(&s->scene, &ticket) < 0) {
        f->fault = true;
        return -1;
    }
    return result ? fail(ECANCELED) : 1;
unused:
    {
        int saved = errno;
        if(s->scene.owner && pvr_bank_scene_discard(&s->scene) < 0) return -1;
        if(ovl_bank_release(&s->token) < 0) return -1;
        return result < 0 ? fail(saved) : 0;
    }
}

int pvr_bank_frames_tick(pvr_bank_frames_t *f, pvr_bank_update_fn update, void *data) {
    if(!f || f->owner != thd_get_current() || !update || f->closing || (!f->group.active && !f->pending)) return fail(EINVAL);
    if(f->fault) return fail(EIO);
    if(f->ticking) return fail(EBUSY);
    frame_slot_t *slot = NULL;
    f->ticking = true;
    int status = -1;
    if(!collect(f, &slot) && !advance(f))
        status = slot && f->group.active ? submit(f, slot, update, data) : 2;
    f->ticking = false;
    return status;
}

int pvr_bank_frames_run(pvr_bank_frames_t *f, pvr_bank_update_fn update, void *data) {
    int status;
    while((status = pvr_bank_frames_tick(f, update, data)) > 0)
        if(status == 2) thd_pass();
    return status;
}

int pvr_bank_frames_close(pvr_bank_frames_t **frames) {
    if(!frames || !*frames || (*frames)->owner != thd_get_current()) return fail(EINVAL);
    pvr_bank_frames_t *f = *frames;
    if(f->ticking) return fail(EBUSY);
    f->closing = true;
    if(f->worker) {
        {
            irq_disable_scoped();
            f->stop = true;
            if(f->reading) return fail(EAGAIN);
        }
        thd_worker_destroy(f->worker);
        f->worker = NULL;
    }
    if(f->pending && ovl_bank_retire(&f->pending) < 0) return -1;
    if(f->fault) return fail(EIO);
    frame_slot_t *unused = NULL;
    if(collect(f, &unused) < 0) return -1;
    if(f->old) return fail(EAGAIN);
    if(f->group.active) {
        ovl_bank_t *last = f->group.active;
        if(ovl_bank_deactivate(&f->group) < 0) return -1;
        f->old = last;
        if(ovl_bank_retire(&f->old) < 0)
            return errno == EBUSY ? fail(EAGAIN) : -1;
    }
    if(f->heap.slots) {
        pvr_texture_heap_slot_t *slots = f->heap.slots;
        if(pvr_texture_heap_close(&f->heap) < 0) return -1;
        free(slots);
    }
    if(f->owns_driver && pvr_shutdown() < 0) return -1;
    dispose(f);
    *frames = NULL;
    return 0;
}

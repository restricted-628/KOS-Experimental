/* KallistiOS ##version## */
#include <dc/pvr_bank_frames.h>
#include <kos/thread.h>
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
    pvr_texture_heap_t heap;
    pvr_bank_t bank;
    ovl_bank_options_t loading;
    ovl_bank_group_t group;
    ovl_bank_t *pending, *old;
    frame_slot_t slots[FRAME_COUNT];
    bool owns_driver, compact, moving, closing, ticking, drawing, fault;
};

static int fail(int code) {
    errno = code;
    return -1;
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
    pvr_bank_frames_t *f = calloc(1, sizeof(*f));
    if(!f) return -1;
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
    if(!c->borrow_driver) {
        if(pvr_init_defaults() < 0) goto error;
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
        if(f->owns_driver) pvr_shutdown();
        free(slots);
        dispose(f);
        return fail(saved);
    }
}

int pvr_bank_frames_load(pvr_bank_frames_t *f, const char *path,
                         const ovl_bank_catalog_t *catalog) {
    if(!f || f->closing || f->fault) return fail(EINVAL);
    if(f->old || f->pending || f->drawing) return fail(EBUSY);
    if(ovl_bank_prepare_async(&f->pending, path, catalog, &f->loading) < 0) {
        f->old = f->pending;
        f->pending = NULL;
        return -1;
    }
    return 0;
}

static int collect(pvr_bank_frames_t *f, frame_slot_t **available) {
    for(unsigned i = 0; i < FRAME_COUNT; ++i) {
        frame_slot_t *s = &f->slots[i];
        if(s->scene.owner && pvr_bank_scene_retire(&s->scene) < 0) {
            if(errno == EAGAIN) continue;
            return -1;
        }
        if(s->token.bank && ovl_bank_release(&s->token) < 0) return -1;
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

static int advance(pvr_bank_frames_t *f) {
    if(f->pending) {
        int ready = ovl_bank_poll(f->pending);
        if(ready == 1) {
            ovl_bank_t *old = f->group.active;
            if(!ovl_bank_activate(&f->group, f->pending)) {
                f->old = old;
                f->pending = NULL;
            }
            else ready = -1;
        }
        if(ready < 0) {
            f->old = f->pending;
            f->pending = NULL;
            return -1;
        }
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
    bool retired = false;
    for(unsigned i = 0; i < FRAME_COUNT; ++i) {
        frame_slot_t *other = &f->slots[i];
        if(!other->scene.submitted) continue;
        if(pvr_render_ticket_wait(&other->scene.ticket, PVR_RENDER_STAGE_COMPLETE, 2000) < 0 ||
           pvr_bank_scene_retire(&other->scene) < 0 || ovl_bank_release(&other->token) < 0)
            return -1;
        retired = true;
    }
    if(!retired) return fail(EBUSY);
    return pvr_bank_scene_begin(&s->scene, &f->bank, &s->token, frame->ids,
                                frame->count, s->pins, s->bindings);
}

static int submit(pvr_bank_frames_t *f, frame_slot_t *s, pvr_bank_update_fn update, void *data) {
    if(ovl_bank_acquire(&f->group, &s->token) < 0) return -1;
    drawing_t d = {.slot = s};
    pvr_bank_frame_t *frame = &d.frame;
    int result = update(data, &s->token, frame);
    if(result <= 0) goto unused;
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
    result = pvr_frame_submit(&lists, &ticket);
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
    if(!f || !update || f->closing || (!f->group.active && !f->pending)) return fail(EINVAL);
    if(f->fault) return fail(EIO);
    if(f->ticking) return fail(EBUSY);
    frame_slot_t *slot = NULL;
    if(collect(f, &slot) < 0 || advance(f) < 0) return -1;
    if(!slot || !f->group.active) return 2;
    f->ticking = true;
    int status = submit(f, slot, update, data);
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
    if(!frames || !*frames) return fail(EINVAL);
    pvr_bank_frames_t *f = *frames;
    if(f->ticking) return fail(EBUSY);
    f->closing = true;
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

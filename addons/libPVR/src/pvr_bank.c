/* KallistiOS ##version## */
#include <dc/pvr_bank.h>
#include <errno.h>
#include <string.h>

static int fail(int code) {
    errno = code;
    return -1;
}

static unsigned colors(const pvr_bank_layout_t *layout) {
    switch(layout->prototype.format) {
        case PVR_TXR_SURFACE_PAL4BPP: return 16;
        case PVR_TXR_SURFACE_PAL8BPP: return 256;
        default: return 0;
    }
}

static int reserve(void *ctx, const ovl_bank_catalog_t *catalog,
                   const ovl_bank_asset_t *asset, void **cookie,
                   void **destination, size_t *capacity) {
    pvr_bank_t *owner = ctx;
    if(!owner || !owner->records || !owner->layouts || !owner->heap)
        return fail(EINVAL);
    const pvr_bank_layout_t *layout = NULL;
    for(size_t i = 0; i < owner->layout_count; ++i) {
        if(owner->layouts[i].id == asset->layout) {
            if(layout)
                return fail(EINVAL);
            layout = &owner->layouts[i];
        }
    }
    if(!layout || layout->prototype.byte_size != asset->bytes ||
       asset->id > PVR_CHUNK_TEXTURE_IDENTIFIER_MAX)
        return fail(EINVAL);
    unsigned n = colors(layout);
    if(n) {
        bool declared = false;
        for(size_t i = 0; i < asset->required_count; ++i)
            if(asset->requires_ids[i] == layout->palette_id) declared = true;
        if(!declared || n * layout->palette >= 1024) return fail(EINVAL);
        /* The packer verified dependency ordering and uniqueness. */
        for(const ovl_bank_asset_t *dep = catalog->assets; dep != asset; ++dep)
            if(dep->id == layout->palette_id &&
               (dep->kind != OVL_BANK_PALETTE || dep->bytes != n * 4))
                return fail(EINVAL);
    }
    else if(layout->palette_id || layout->palette) return fail(EINVAL);
    if(layout->linear_source && (layout->prototype.mipmapped ||
       layout->prototype.layout != PVR_TXR_SURFACE_TWIDDLED ||
       layout->prototype.format == PVR_TXR_SURFACE_YUV422))
        return fail(ENOTSUP);

    pvr_bank_texture_t *empty = NULL;
    for(size_t i = 0; i < owner->count; ++i) {
        pvr_bank_texture_t *r = &owner->records[i];
        if(!r->references) {
            if(!empty) empty = r;
            continue;
        }
        if(r->ready && r->id == asset->id && r->layout == layout &&
           r->encoded == asset->encoded && r->compressed == asset->compressed &&
           asset->texture_key && r->texture_key == asset->texture_key) {
            if(r->references == SIZE_MAX) return fail(EOVERFLOW);
            ++r->references;
            *cookie = r;
            *destination = NULL;
            *capacity = 0;
            return 0;
        }
    }
    if(!empty)
        return fail(ENOSPC);
    pvr_texture_handle_t h;
    if(pvr_texture_heap_alloc(owner->heap, &layout->prototype, layout->fixed, &h) < 0)
        return -1;
    pvr_texture_write_t write;
    if(pvr_texture_heap_begin_write(owner->heap, h, &write) < 0) {
        int error = errno;
        pvr_texture_heap_free(owner->heap, h);
        return fail(error);
    }
    *empty = (pvr_bank_texture_t){ .layout = layout, .handle = h, .write = write,
        .id = asset->id, .references = 1, .encoded = asset->encoded,
        .compressed = asset->compressed };
    empty->texture_key = asset->texture_key;
    *cookie = empty;
    *destination = write.destination;
    *capacity = write.capacity;
    return layout->linear_source ||
        (n && layout->prototype.layout == PVR_TXR_SURFACE_VQ && layout->prototype.mipmapped);
}

static int copy_staged(void *ctx, void *cookie, size_t offset, const void *src, size_t bytes) {
    (void)ctx;
    pvr_bank_texture_t *r = cookie;
    pvr_txr_surface_t surface = r->layout->prototype;
    surface.vram = r->write.destination;
    surface.capacity = r->write.capacity;
    if(r->layout->linear_source) {
        if(offset || bytes != surface.byte_size) return fail(EINVAL);
        unsigned n = colors(r->layout);
        size_t stride = n == 16 ? surface.width / 2 : surface.width * (n ? 1 : 2);
        return pvr_txr_surface_upload_rect(&surface, 0, 0, 0, surface.width,
                                           surface.height, src, stride);
    }
    return pvr_txr_surface_upload_part(&surface, offset, src, bytes, PVR_TXR_TRANSFER_CPU);
}

static int publish(void *ctx, void *cookie) {
    pvr_bank_t *owner = ctx;
    pvr_bank_texture_t *r = cookie;
    if(pvr_texture_heap_commit_write(owner->heap, &r->write) < 0)
        return -1;
    r->write = (pvr_texture_write_t){0};
    r->ready = true;
    return 0;
}

static int release(void *ctx, void *cookie) {
    pvr_bank_t *owner = ctx;
    pvr_bank_texture_t *r = cookie;
    if(r->references > 1) {
        --r->references;
        return 0;
    }
    if(r->pinned)
        return fail(EBUSY);
    if(r->write.attempt) {
        if(pvr_texture_heap_abort_write(owner->heap, &r->write) < 0)
            return -1;
        r->write = (pvr_texture_write_t){0};
    }
    if(pvr_texture_heap_free(owner->heap, r->handle) < 0)
        return -1;
    *r = (pvr_bank_texture_t){0};
    return 0;
}

ovl_bank_target_t pvr_bank_target(pvr_bank_t *owner) {
    return (ovl_bank_target_t){owner, reserve, copy_staged, publish, release};
}

int pvr_bank_compact_step(pvr_bank_t *owner) {
    if(!owner || !owner->records) return fail(EINVAL);
    pvr_texture_move_t move;
    int moved = pvr_texture_heap_compact_step(owner->heap, &move);
    if(moved != 1) return moved;
    for(size_t i = 0; i < owner->count; ++i) {
        pvr_bank_texture_t *r = &owner->records[i];
        if(r->references && r->handle.slot == move.before.slot &&
           r->handle.generation == move.before.generation) {
            r->handle = move.after;
            return 1;
        }
    }
    return fail(ESTALE); /* Foreign allocation in a dedicated heap. */
}

static int palette(pvr_bank_t *owner, pvr_bank_texture_t *record,
                   const ovl_bank_token_t *token) {
    const pvr_bank_layout_t *layout = record->layout;
    unsigned n = colors(layout);
    if(!n) return 0;
    unsigned first = n * layout->palette;
    ovl_bank_view_t view;
    if(ovl_bank_get(token, layout->palette_id, &view) < 0)
        return -1;
    if(view.asset->kind != OVL_BANK_PALETTE || view.asset->bytes != n * 4 || !view.data)
        return fail(EINVAL);
    /* IDs are local to each bank. Same ID in a different bank need not
       mean the same colors. Never rewrite a palette still being sampled. */
    for(size_t i = 0; i < owner->count; ++i) {
        const pvr_bank_texture_t *r = &owner->records[i];
        if(!r->pinned || !r->palette_data) continue;
        unsigned width = colors(r->layout);
        unsigned start = width * r->layout->palette;
        if(start >= first + n || first >= start + width) continue;
        if(start != first || width != n || r->palette_data != view.data)
            return fail(EBUSY);
        record->palette_data = view.data;
        return 0;
    }
    if(pvr_set_pal_entries(first, view.data, n) < 0)
        return -1;
    record->palette_data = view.data;
    return 0;
}

static int unpin(pvr_bank_scene_t *scene, bool submitted) {
    if(!scene || scene->self != scene || !scene->owner || scene->submitted != submitted)
        return fail(EINVAL);
    if(submitted) {
        pvr_render_stage_t stage;
        if(pvr_render_ticket_get_stage(&scene->ticket, &stage) < 0)
            return -1;
        if(stage < PVR_RENDER_STAGE_COMPLETE)
            return fail(EAGAIN);
    }
    while(scene->count) {
        pvr_bank_texture_t *r = scene->pins[scene->count - 1];
        if(r->pinned == 1) {
            /* All consumers of this physical pin have retired or discarded. */
            if(pvr_texture_heap_discard(scene->owner->heap, r->handle) < 0)
                return -1;
            r->surface = NULL;
            r->palette_data = NULL;
        }
        --r->pinned;
        --scene->count;
    }
    *scene = (pvr_bank_scene_t){0};
    return 0;
}

int pvr_bank_scene_discard(pvr_bank_scene_t *scene) {
    return unpin(scene, false);
}

int pvr_bank_scene_retire(pvr_bank_scene_t *scene) {
    return unpin(scene, true);
}

int pvr_bank_scene_track(pvr_bank_scene_t *scene, const pvr_render_ticket_t *ticket) {
    if(!scene || scene->self != scene || !scene->owner || !ticket || !ticket->id)
        return fail(EINVAL);
    if(scene->submitted) {
        const pvr_render_ticket_t *t = &scene->ticket;
        return t->id == ticket->id && t->target == ticket->target &&
               t->width == ticket->width && t->height == ticket->height &&
               t->stride == ticket->stride && t->to_texture == ticket->to_texture ?
               0 : fail(EINVAL);
    }
    scene->ticket = *ticket;
    scene->submitted = true;
    return 0;
}

int pvr_bank_scene_begin(pvr_bank_scene_t *scene, pvr_bank_t *owner,
                         const ovl_bank_token_t *token, const uint16_t *ids, size_t count,
                         pvr_bank_texture_t **pins, pvr_chunk_texture_binding_t *bindings) {
    if(!scene || scene->owner || !owner || !owner->records || !pins || !bindings ||
       !ids || !count || count > owner->count)
        return fail(EINVAL);
    *scene = (pvr_bank_scene_t){.self = scene, .owner = owner, .pins = pins};
    for(size_t i = 0; i < count; ++i) {
        ovl_bank_view_t view;
        if(ovl_bank_get(token, ids[i], &view) < 0) goto rollback;
        /* The resident cookie points directly into this registry. */
        pvr_bank_texture_t *r = view.resource;
        uintptr_t offset = (uintptr_t)r - (uintptr_t)owner->records;
        if(offset >= owner->count * sizeof(*r) || offset % sizeof(*r) ||
           !r->ready || r->id != ids[i]) {
            errno = ESTALE;
            goto rollback;
        }
        if(r->pinned == SIZE_MAX) {
            errno = EOVERFLOW;
            goto rollback;
        }
        if(palette(owner, r, token) < 0) goto rollback;
        if(!r->pinned && pvr_texture_heap_pin(owner->heap, r->handle, &r->surface) < 0) {
            r->palette_data = NULL;
            goto rollback;
        }
        ++r->pinned;
        pins[scene->count++] = r;
        bindings[i] = (pvr_chunk_texture_binding_t){ids[i], r->layout->palette, r->surface};
    }
    pvr_chunk_texture_table_t table = {bindings, count};
    if(pvr_chunk_texture_table_open(&table, &scene->table) == 0) return 0;
rollback:
    {
        int saved = errno;
        if(pvr_bank_scene_discard(scene) < 0) return -1;
        return fail(saved);
    }
}

/* KallistiOS ##version##
   Opt-in, relocatable sampled textures.
*/
#ifndef __DC_PVR_TEXTURE_HEAP_H
#define __DC_PVR_TEXTURE_HEAP_H

#include <dc/pvr.h>

__BEGIN_DECLS

typedef struct pvr_texture_heap_slot {
    pvr_txr_surface_t surface;
    size_t offset, span;
    uint64_t generation, writer;
    pvr_render_ticket_t ticket;
    pvr_txr_request_t *upload;
    bool fixed, ready, pinned, reading;
} pvr_texture_heap_slot_t;

typedef struct pvr_texture_heap {
    pvr_mem_reservation_t reservation;
    pvr_texture_heap_slot_t *slots;
    size_t count;
    uint64_t serial;
    bool fragmented;       /**< Last allocation had enough free bytes but no suitable hole. */
    bool compact_deferred; /**< A lower fit was blocked by a live pin on the last scan. */
} pvr_texture_heap_t;

typedef struct pvr_texture_handle {
    const pvr_texture_heap_t *owner;
    size_t slot;
    uint64_t generation;
} pvr_texture_handle_t;

/** One successful move. Replace the asset's handle and invalidate all cached
    material/TA headers for 'before'. Acquire 'after' and rebuild them using
    pvr_txr_surface_get_texture_address() before submitting them again. */
typedef struct pvr_texture_move {
    pvr_texture_handle_t before, after;
} pvr_texture_move_t;

/** Initialize a zero-initialized owner with one new VRAM reservation and
    caller-supplied slot records. Serialize calls on one ordinary thread.
    Keep the owner and records stationary until close. Never reset the PVR
    allocator while a heap is open. Reopen the same owner without zeroing it
    to preserve stale-handle detection. Treat owner and slot fields as private.
    Only an exclusive write token permits external DMA into the heap.
    Render targets and scanout remain outside this sampled-texture owner. */
int pvr_texture_heap_open(pvr_texture_heap_t *heap, size_t bytes,
                          pvr_texture_heap_slot_t *slots, size_t count);
/** Close after removing every allocation. EBUSY leaves ownership intact. */
int pvr_texture_heap_close(pvr_texture_heap_t *heap);
/** Allocate an initialized unbound layout, initially unpublished. Fixed
    textures occupy an immovable range within the same reservation. */
int pvr_texture_heap_alloc(pvr_texture_heap_t *heap,
                           const pvr_txr_surface_t *layout, bool fixed,
                           pvr_texture_handle_t *handle);
int pvr_texture_heap_free(pvr_texture_heap_t *heap, pvr_texture_handle_t handle);
/** Exclusive, single-use destination for an external producer. Write only
    to destination (physical storage, including the codebook for compact VQ).
    bytes is the complete encoded image. Any transfer padding must also fit
    within capacity. Do not retain the pointer after commit or abort. */
typedef struct pvr_texture_write {
    pvr_texture_handle_t handle;
    uint64_t attempt;
    pvr_ptr_t destination;
    size_t bytes, capacity;
} pvr_texture_write_t;

/** Borrow an unpublished allocation. The owner must serialize all calls and
    hold the token until the producer AND its callbacks have retired, including
    on timeout or cancellation. Do not finish a write from an interrupt. */
int pvr_texture_heap_begin_write(pvr_texture_heap_t *heap, pvr_texture_handle_t handle,
                                 pvr_texture_write_t *write);
/** Publish after verifying the complete encoded image and retiring the writer. */
int pvr_texture_heap_commit_write(pvr_texture_heap_t *heap, const pvr_texture_write_t *write);
/** Retire a failed write. The allocation stays unreadable and can be reused. */
int pvr_texture_heap_abort_write(pvr_texture_heap_t *heap, const pvr_texture_write_t *write);

/** Replace the entire encoded image by synchronous CPU copy or asynchronous
    DMA. For DMA keep the source until retire observes terminal status. */
int pvr_texture_heap_upload(pvr_texture_heap_t *heap, pvr_texture_handle_t handle,
                            const void *source, size_t bytes, bool async_dma);
/** Acquire one exclusive scene pin. Use the returned view only to build
    sampling headers for this scene. A second scene waits for the first.
    The view and compiled headers are valid only for this generation. */
int pvr_texture_heap_pin(pvr_texture_heap_t *heap, pvr_texture_handle_t handle,
                         const pvr_txr_surface_t **view);
/** Attach the exact ticket from the scene consuming this pin. If submission
    is uncertain and no ticket exists, keep the pin. */
int pvr_texture_heap_track(pvr_texture_heap_t *heap, pvr_texture_handle_t handle,
                           const pvr_render_ticket_t *ticket);
/** Drop a pin without an attached heap ticket. Discard unsubmitted commands
    first. An external owner such as pvr_bank must also have observed COMPLETE
    for every submitted scene sharing the pin. */
int pvr_texture_heap_discard(pvr_texture_heap_t *heap, pvr_texture_handle_t handle);
/** Poll the previously attached render ticket or upload request. EAGAIN or
    unknown custody retains the pin. A terminal failed upload stays unreadable. */
int pvr_texture_heap_retire(pvr_texture_heap_t *heap, pvr_texture_handle_t handle);
/** Move at most one unpinned movable texture into a lower, disjoint free span.
    Returns 1 and publishes the handle pair after the synchronous copy,
    0 when no such move exists, or -1 on error with old bindings intact.
    No overlapping moves, asynchronous copies, or implicit header rewriting.
    Loop during a caller-chosen maintenance interval to compact further. */
int pvr_texture_heap_compact_step(pvr_texture_heap_t *heap, pvr_texture_move_t *move);

__END_DECLS
#endif

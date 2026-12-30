/* KallistiOS ##version##
   Optional libPVR bindings for libOVL resource banks. */
#ifndef __DC_PVR_BANK_H
#define __DC_PVR_BANK_H

#include <dc/pvr/pvr_texture_heap.h>
#include <dc/pvr_chunk_binding.h>
#include <kos/ovl_bank.h>

__BEGIN_DECLS

typedef struct pvr_bank_layout {
    uint32_t id;
    pvr_txr_surface_t prototype; /* Initialized, unbound, native encoded layout. */
    uint8_t palette;
    uint32_t palette_id;         /* Required for indexed surfaces. */
    bool linear_source;          /* Convert tightly packed linear pixels to single-level twiddled. */
    bool fixed;                /**< Keep the same VRAM range until final release. */
} pvr_bank_layout_t;

typedef struct pvr_bank_texture {
    const pvr_bank_layout_t *layout;
    pvr_texture_handle_t handle;
    pvr_texture_write_t write;
    const void *texture_key;
    uint32_t id, encoded;
    size_t references;          /**< Resident bank references. */
    size_t pinned;              /**< Independent live scene holds. */
    const pvr_txr_surface_t *surface;
    const void *palette_data;
    bool compressed, ready;
} pvr_bank_texture_t;

/** Caller-owned registry. Initialize with a dedicated empty heap, immutable
    layouts with distinct IDs and zeroed texture records. Use only the bank
    adapter for this heap, including compaction. Keep records stationary. */
typedef struct pvr_bank {
    pvr_texture_heap_t *heap;
    const pvr_bank_layout_t *layouts;
    size_t layout_count;
    pvr_bank_texture_t *records;
    size_t count;
} pvr_bank_t;

ovl_bank_target_t pvr_bank_target(pvr_bank_t *owner);
/** Move one eligible texture. Rebuild bindings for every scene. */
int pvr_bank_compact_step(pvr_bank_t *owner);

/** Caller supplies parallel arrays with at least count elements. Keep this
    object, arrays and bank token live and stationary until discard or successful
    retirement. Each simultaneous scene needs separate storage and a token.
    Multiple scenes may sample the same texture. They share a physical heap
    pin, never a ticket. Use a single owner thread for all bank operations.
    Do not retain the table, addresses or compiled headers between scenes. */
typedef struct pvr_bank_scene {
    struct pvr_bank_scene *self;
    pvr_bank_t *owner;
    pvr_bank_texture_t **pins;
    pvr_chunk_texture_table_view_t table;
    size_t count;
    bool submitted;
    pvr_render_ticket_t ticket;
} pvr_bank_scene_t;

/** Resolve sorted texture IDs and pin the entire set or unwind. Use a
    zeroed scene. Indexed textures require exclusive palette bank ownership
    by this registry and global ARGB8888 palette mode. A live palette range
    can only be reused with the same resident palette data and range. */
int pvr_bank_scene_begin(pvr_bank_scene_t *scene, pvr_bank_t *owner,
                         const ovl_bank_token_t *token, const uint16_t *ids, size_t count,
                         pvr_bank_texture_t **pins, pvr_chunk_texture_binding_t *bindings);
/** Discard only if no command referencing this scene was submitted. */
int pvr_bank_scene_discard(pvr_bank_scene_t *scene);
/** Attach the exact successful finish ticket. On failure retain and retry
    with the same ticket. Never discard uncertain submissions. */
int pvr_bank_scene_track(pvr_bank_scene_t *scene, const pvr_render_ticket_t *ticket);
/** EAGAIN retains every hold until this scene reaches COMPLETE. */
int pvr_bank_scene_retire(pvr_bank_scene_t *scene);

__END_DECLS
#endif

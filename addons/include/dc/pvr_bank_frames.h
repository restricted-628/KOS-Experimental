/* KallistiOS ##version##
   Optional direct frame loop for libPVR and libOVL. */
#ifndef __DC_PVR_BANK_FRAMES_H
#define __DC_PVR_BANK_FRAMES_H

#include <dc/pvr_bank.h>

__BEGIN_DECLS

typedef struct pvr_bank_frames pvr_bank_frames_t;

/** Optional direct tile-major registration. For a borrowed driver only
    count is needed. It must match the already configured driver. */
typedef struct pvr_bank_multipass {
    const pvr_init_params_t *params;
    const pvr_pass_config_t *passes;
    size_t count;
    const pvr_multipass_options_t *options;
    const pvr_pass_routes_t *routes;
} pvr_bank_multipass_t;

typedef struct pvr_bank_frames_config {
    const pvr_bank_layout_t *layouts; /**< Borrowed through close. */
    size_t layout_count;
    size_t textures;             /**< Distinct live textures across both generations. */
    size_t vram_bytes;
    ovl_bank_options_t loading;  /**< The loop supplies the texture target. */
    bool borrow_driver;          /**< Caller owns direct PVR init/shutdown. */
    bool compact;                /**< One move per maintenance tick. On fragmentation
                                      a load can drain blocking tickets and retry. */
    const pvr_bank_multipass_t *multipass; /**< NULL for one ordinary pass. */
    bool manual_io;              /**< Opt out of the automatic read-ahead thread. */
} pvr_bank_frames_config_t;

/** The list is already open. Return nonzero at a primitive boundary to stop
    submission. The submitted prefix still receives a retirement ticket. */
typedef int (*pvr_bank_draw_fn)(void *data, const ovl_bank_token_t *token,
                                const pvr_chunk_texture_table_view_t *textures);

/** All passes use the frame's texture table and retire together. */
typedef int (*pvr_bank_pass_fn)(void *data, const ovl_bank_token_t *token,
                                const pvr_chunk_texture_table_view_t *textures,
                                size_t pass, pvr_list_t list);

typedef struct pvr_bank_frame {
    const uint16_t *ids;         /**< Sorted, distinct IDs valid through draw. */
    size_t count;                /**< Zero gives draw callbacks a NULL table. */
    pvr_bank_draw_fn opaque, punch_through, translucent;
    void *data;
    /** In multipass mode fill one list bit mask per configured pass and set
        draw_pass instead of the three single-pass callbacks. */
    uint32_t masks[PVR_MULTIPASS_MAX_PASSES];
    pvr_bank_pass_fn draw_pass;
} pvr_bank_frame_t;

/** Called with a zeroed frame after activation and before drawing. Return 1
    to draw, 0 to end the loop or -1 for error. May request the next bank
    with load. Do not retain or release the borrowed token or reenter tick. */
typedef int (*pvr_bank_update_fn)(void *data, const ovl_bank_token_t *token,
                                  pvr_bank_frame_t *frame);

/** Use one ordinary owner thread. Start with a NULL output. Setup allocates
    three independent frame slots and initializes PVR unless borrowed. */
int pvr_bank_frames_open(pvr_bank_frames_t **out, const pvr_bank_frames_config_t *config);
/** Schedule the first or replacement bank. Reserve synchronously and stream
    payloads on an ordinary read-ahead worker. Ticks publish completed
    batches and run staging/decoding on the owner. In manual_io mode call
    pump between frames to advance a pending transfer. EBUSY while another generation loads or drains.
    Keep catalogs and the disc mounted until close. */
int pvr_bank_frames_load(pvr_bank_frames_t *frames, const char *path,
                         const ovl_bank_catalog_t *catalog);
/** Retire completed tickets and progress I/O without drawing or activating. Returns
    1 when ready, 0 when idle or pending, -1 on failure. Owner thread only. */
int pvr_bank_frames_pump(pvr_bank_frames_t *frames);
/** 1 submitted, 2 waiting for a free slot or initial load, 0 stopped, -1
    error. A stopped draw returns -1 with its prefix retained. On driver
    failure after entering draw without a ticket, holds remain quarantined
    and close reports EIO. Never reuse their storage or shut down under them. */
int pvr_bank_frames_tick(pvr_bank_frames_t *frames, pvr_bank_update_fn update, void *data);
/** Tick until update stops or an error occurs. Still call close in both cases. */
int pvr_bank_frames_run(pvr_bank_frames_t *frames, pvr_bank_update_fn update, void *data);
/** Stop loading, retire tickets, release banks and shut down owned resources.
    Retry on EAGAIN. Only a successful close clears the handle. */
int pvr_bank_frames_close(pvr_bank_frames_t **frames);

__END_DECLS
#endif

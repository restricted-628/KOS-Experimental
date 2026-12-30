/* KallistiOS ##version##
   Optional single-pass frame loop for libPVR and libOVL. */
#ifndef __DC_PVR_BANK_FRAMES_H
#define __DC_PVR_BANK_FRAMES_H

#include <dc/pvr_bank.h>

__BEGIN_DECLS

typedef struct pvr_bank_frames pvr_bank_frames_t;

typedef struct pvr_bank_frames_config {
    const pvr_bank_layout_t *layouts; /**< Borrowed through close. */
    size_t layout_count;
    size_t textures;             /**< Distinct live textures across both generations. */
    size_t vram_bytes;
    ovl_bank_options_t loading;  /**< The loop supplies the texture target. */
    bool borrow_driver;          /**< Caller owns single-pass direct PVR init/shutdown. */
    bool compact;                /**< Try one move per tick after bank retirement. */
} pvr_bank_frames_config_t;

/** The list is already open. Return nonzero at a primitive boundary to stop
    submission. The submitted prefix still receives a retirement ticket. */
typedef int (*pvr_bank_draw_fn)(void *data, const ovl_bank_token_t *token,
                                const pvr_chunk_texture_table_view_t *textures);

typedef struct pvr_bank_frame {
    const uint16_t *ids;         /**< Sorted, distinct IDs valid through draw. */
    size_t count;                /**< Zero gives draw callbacks a NULL table. */
    pvr_bank_draw_fn opaque, punch_through, translucent;
    void *data;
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
    payloads during ticks. EBUSY while another generation loads or drains.
    Keep catalogs and the disc mounted until close. */
int pvr_bank_frames_load(pvr_bank_frames_t *frames, const char *path,
                         const ovl_bank_catalog_t *catalog);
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

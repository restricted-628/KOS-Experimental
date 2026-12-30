/* KallistiOS ##version##
   Banked game loop with independent workers and optional add-on services. */
#ifndef __DC_PVR_GAME_H
#define __DC_PVR_GAME_H

#include <dc/pvr_bank_frames.h>
#include <kos/game_worker.h>
#include <kos/fiber_service.h>
#include <kos/game_disc.h>

__BEGIN_DECLS

typedef struct pvr_game pvr_game_t;

typedef enum pvr_game_role {
    PVR_GAME_SIMULATION, PVR_GAME_ANIMATION, PVR_GAME_STREAM,
    PVR_GAME_AUDIO, PVR_GAME_SAVE, PVR_GAME_NETWORK, PVR_GAME_ROLES
} pvr_game_role_t;

/** Each configured role gets a thread and a task fiber. A NULL handler
    omits both. Zero stack_bytes selects the corresponding game preset. */
typedef game_worker_config_t pvr_game_service_t;

/** Optional render preparation with one job in flight. Snapshot on the game
    thread after update. Return 1 for work, 0 to skip or -1 for error. Copy
    inputs or retain independent references. Never queue a borrowed frame
    token, texture address, compiled header or PVR list state. The render
    service writes a complete CPU result and returns zero or an errno value.
    Release runs once on the owner for each accepted snapshot after the last
    use of its input, including skipped work at shutdown. Output must have no
    borrowed references to the snapshot. */
typedef struct pvr_game_prepare {
    size_t input_bytes, output_bytes, stack_bytes;
    int (*snapshot)(void *data, const ovl_bank_token_t *token, void *input);
    int (*work)(game_worker_t *self, const void *input, void *output);
    void (*release)(void *data, void *input);
    prio_t priority; /**< Render preparation thread priority, zero for default. */
} pvr_game_prepare_t;

typedef struct pvr_game_config {
    pvr_bank_frames_config_t frames;
    pvr_game_service_t services[PVR_GAME_ROLES];
    pvr_game_prepare_t prepare;
    /** Optional add-on executor. Register at least one service here and
        keep its storage alive through close. Leave NULL to reserve the
        executor for the application or use an existing external executor.
        No game worker is registered on this executor. */
    int (*register_jobs)(fiber_service_executor_t *executor, void *data);
    /** Optional application disc task. Its adapter belongs to this loop.
        Entry must retire its reads even on cancellation. */
    game_disc_entry_t disc_entry;
    size_t disc_capacity;         /**< Zero selects two live handles. */
    void *data;
} pvr_game_config_t;

/** Current-generation CPU output, or NULL until a result is ready. Remains
    stable through this draw. Same return convention as pvr_bank_update_fn. */
typedef int (*pvr_game_update_fn)(pvr_game_t *game, void *data, const ovl_bank_token_t *token,
                                  const void *prepared, pvr_bank_frame_t *frame);

/** One ordinary owner thread for everything except post. Use a NULL handle.
    The configuration is copied. Referenced data must remain valid through
    close. Close any non-NULL handle retained after failed setup. */
int pvr_game_open(pvr_game_t **out, const pvr_game_config_t *config);
int pvr_game_load(pvr_game_t *game, const char *path, const ovl_bank_catalog_t *catalog);
/** Bounded mailbox post. EAGAIN means the message was not accepted. */
int pvr_game_post(pvr_game_t *game, pvr_game_role_t role, uintptr_t tag, uintptr_t value);
/** Progress the disc task, ticket retirement and bank reads without
    submitting or activating a scene. Same result as pvr_bank_frames_pump. */
int pvr_game_pump(pvr_game_t *game);
/** 1 submitted, 2 waiting, 0 stopped, -1 on error. */
int pvr_game_tick(pvr_game_t *game, pvr_game_update_fn update);
int pvr_game_run(pvr_game_t *game, pvr_game_update_fn update);
/** Stop external producers and drain mandatory work first. Cooperatively
    stop disc and service jobs before releasing banks. Retry EAGAIN. */
int pvr_game_close(pvr_game_t **game);

__END_DECLS
#endif

/* KallistiOS ##version## */
/** \file kos/game_disc.h
    \brief Direct GD-DMA task with a dedicated application fiber stack.

    Attach the ordinary game thread and create its fiber_disc adapter once.
    Each task runs on that thread. It may await several reads in sequence.
    It must destroy its retired handles before returning. Drive all tasks
    through completion even after requesting fiber_disc_shutdown().
*/
#ifndef __KOS_GAME_DISC_H
#define __KOS_GAME_DISC_H

#include <kos/fiber.h>
#include <kos/fiber_disc.h>
#include <errno.h>

__BEGIN_DECLS

typedef void (*game_disc_entry_t)(fiber_disc_t *disc, void *data);

typedef struct game_disc_task {
    kfiber_t *fiber;
    fiber_disc_t *disc;
    game_disc_entry_t entry;
    void *data;
    uint8_t stack[8192] __attribute__((aligned(32)));
} game_disc_task_t;

static inline void game_disc_dispatch(void *data) {
    game_disc_task_t *task = (game_disc_task_t *)data;
    task->entry(task->disc, task->data);
}

/** Register a zeroed, stationary task. Entry starts on the first poll. */
static inline int game_disc_start(game_disc_task_t *task, fiber_disc_t *disc,
                                  game_disc_entry_t entry, void *data) {
    if(!task || task->fiber || !disc || !entry || !fiber_main() ||
       fiber_current() != fiber_main()) {
        errno = EINVAL;
        return -1;
    }
    task->disc = disc;
    task->entry = entry;
    task->data = data;
    task->fiber = fiber_create(task->stack, sizeof(task->stack), game_disc_dispatch, task);
    return task->fiber ? 0 : -1;
}

/** Pump retirements and dispatch the task at most once on its owning main
    fiber. Return 0 while pending, 1 after entry returns and the stack is
    reusable, -1 on scheduler error. Inspect I/O results inside entry. */
static inline int game_disc_poll(game_disc_task_t *task) {
    if(!task || !task->fiber) {
        errno = EINVAL;
        return -1;
    }
    if(fiber_disc_pump(task->disc) < 0) return -1;
    kfiber_state_t state = fiber_get_state(task->fiber);
    if(state == KFIBER_STATE_READY) {
        if(fiber_switch(task->fiber) < 0) return -1;
        state = fiber_get_state(task->fiber);
    }
    if(state == KFIBER_STATE_INVALID) return -1;
    if(state != KFIBER_STATE_FINISHED) return 0;
    if(fiber_destroy(task->fiber) < 0) return -1;
    task->fiber = NULL;
    return 1;
}

__END_DECLS
#endif

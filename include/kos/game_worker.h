/* KallistiOS ##version## */
/** \file kos/game_worker.h
    \brief A joinable game thread with a persistent task fiber and bounded mailbox.

    Each enabled worker sleeps on its own KOS thread. Its main fiber dispatches
    messages to one child fiber with math context preservation. The handler can
    yield with fiber_switch(fiber_main()) and resumes before the next message.
    No fiber service executor is acquired. Use KOS synchronization across
    threads. A parked fiber-local wait cannot make progress on its own here
    and resumes with EDEADLK or ECANCELED. Keep waits bounded for shutdown.
*/
#ifndef __KOS_GAME_WORKER_H
#define __KOS_GAME_WORKER_H

#include <kos/thread.h>
#include <kos/fiber.h>

__BEGIN_DECLS

typedef struct game_worker game_worker_t;
typedef struct game_worker_message {
    uintptr_t tag, value;
} game_worker_message_t;

typedef void (*game_worker_handler_t)(game_worker_t *self,
                                      game_worker_message_t message, void *data);

typedef struct game_worker_config {
    game_worker_handler_t handle;
    void *data;
    size_t depth;       /**< Zero selects four queued messages. */
    size_t stack_bytes; /**< Child fiber stack. Zero selects 8 KiB. */
    prio_t priority;    /**< Zero selects the normal KOS thread priority. */
} game_worker_config_t;

/** Create a worker and wait for attachment and fiber creation. The dispatch
    thread has a separate 8 KiB stack. The worker copies the configuration. */
game_worker_t *game_worker_create(const char *label, const game_worker_config_t *config);
/** Nonblocking FIFO post. EAGAIN if full. Pointers remain borrowed. */
int game_worker_post(game_worker_t *worker, uintptr_t tag, uintptr_t value);
/** Reject further messages and abandon queued work. Running handlers must
    return before the thread can be joined. Signal all dependent workers first. */
void game_worker_request_stop(game_worker_t *worker);
bool game_worker_stopping(const game_worker_t *worker);
/** Stop producers first. Stop and join from an ordinary owner thread.
    Only a successful join releases storage and clears the handle. */
int game_worker_destroy(game_worker_t **worker);

__END_DECLS
#endif

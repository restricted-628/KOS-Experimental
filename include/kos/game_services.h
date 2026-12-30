/* KallistiOS ##version## */
/** \file kos/game_services.h
    \brief Optional stack and mailbox presets for one game-owned executor.

    Declare just the services you use in static storage. Add them before
    starting the executor. A handler receives one copied message per call,
    may post to another service, and must return or yield promptly. Keep
    blocking I/O, device drivers and PVR submission on their owners.
*/
#ifndef __KOS_GAME_SERVICES_H
#define __KOS_GAME_SERVICES_H

#include <kos/fiber_service.h>
#include <errno.h>

__BEGIN_DECLS

typedef void (*game_service_handler_t)(fiber_service_t *self,
                                        fiber_service_message_t message, void *data);

typedef struct game_service {
    fiber_service_t *handle;
    game_service_handler_t handler;
    void *data;
} game_service_t;

/** Initial budgets for bounded jobs. Keep bulk buffers off these stacks.
    Use GAME_SERVICE_STORAGE with a larger budget for custom workloads. */
#define GAME_SERVICE_STORAGE(bytes) struct { \
    game_service_t service; \
    uint8_t stack[bytes] __attribute__((aligned(32))); \
}

typedef GAME_SERVICE_STORAGE(8192) game_simulation_t; /**< Input snapshots and simulation steps. */
typedef GAME_SERVICE_STORAGE(16384) game_animation_t; /**< Pose, visibility and render preparation. */
typedef GAME_SERVICE_STORAGE(16384) game_stream_t;    /**< Asset selection and incremental unpacking. */
typedef GAME_SERVICE_STORAGE(8192) game_audio_t;      /**< Mix decisions and audio commands. */
typedef GAME_SERVICE_STORAGE(8192) game_save_t;       /**< Save snapshots and serialization. */
typedef GAME_SERVICE_STORAGE(8192) game_network_t;    /**< Packet handling and replication policy. */

static inline void game_service_dispatch(fiber_service_t *self, void *data) {
    game_service_t *job = (game_service_t *)data;
    fiber_service_message_t message;
    while(!fiber_service_stop_requested(self) &&
          fiber_service_receive(self, &message, 0) == 0) {
        job->handler(self, message, job->data);
        if(fiber_service_yield(self) < 0) break;
    }
}

static inline int game_service_register(fiber_service_executor_t *executor,
                                         game_service_t *job, void *stack, size_t bytes,
                                         size_t depth, game_service_handler_t handler,
                                         void *data) {
    if(!handler || !depth || job->handle) {
        errno = EINVAL;
        return -1;
    }
    job->handler = handler;
    job->data = data;
    job->handle = fiber_service_add(executor, stack, bytes, game_service_dispatch, job);
    if(!job->handle) return -1;
    return fiber_service_queue_configure(job->handle, depth);
}

/** Pass a zeroed, stationary preset variable. On registration failure destroy
    the unstarted executor. Reset service fields only after destroy succeeds. */
#define game_service_add(executor, preset, depth, handler, data) \
    game_service_register((executor), &(preset).service, (preset).stack, \
                          sizeof((preset).stack), (depth), (handler), (data))

/** Same delivery and EAGAIN backpressure rules as fiber_service_post(). */
static inline int game_service_send(const game_service_t *dest, uintptr_t tag, uintptr_t value) {
    fiber_service_message_t message = {tag, value};
    return fiber_service_post(dest->handle, &message);
}

__END_DECLS
#endif

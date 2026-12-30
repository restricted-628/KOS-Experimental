/* KallistiOS ##version## */
#include <kos/game_worker.h>
#include <kos/irq.h>
#include <kos/sem.h>
#include <errno.h>
#include <stdlib.h>
#include "fiber_internal.h"

struct game_worker {
    game_worker_config_t config;
    kthread_t *thread;
    void *stack;
    semaphore_t started, work;
    size_t head, count;
    bool stopping, handling;
    int error;
    game_worker_message_t current, queue[];
};

static int fail(int error) {
    errno = error;
    return -1;
}

bool game_worker_stopping(const game_worker_t *w) {
    irq_disable_scoped();
    return w->stopping;
}

void game_worker_request_stop(game_worker_t *w) {
    irq_disable_scoped();
    if(w && !w->stopping) {
        w->stopping = true;
        sem_signal(&w->work);
    }
}

int game_worker_post(game_worker_t *w, uintptr_t tag, uintptr_t value) {
    if(!w) return fail(EINVAL);
    irq_disable_scoped();
    if(w->error) return fail(w->error);
    if(w->stopping) return fail(ECANCELED);
    if(w->count == w->config.depth) return fail(EAGAIN);
    size_t tail = w->head + w->count;
    if(tail >= w->config.depth) tail -= w->config.depth;
    w->queue[tail] = (game_worker_message_t){tag, value};
    ++w->count;
    return sem_signal(&w->work);
}

static void task(void *data) {
    game_worker_t *w = data;
    while(!game_worker_stopping(w)) {
        w->config.handle(w, w->current, w->config.data);
        w->handling = false;
        if(fiber_switch(fiber_main()) < 0) {
            w->error = errno;
            return;
        }
    }
}

static void *dispatch(void *data) {
    game_worker_t *w = data;
    kfiber_t *child = NULL;
    if(fiber_attach_ex(KFIBER_ATTACH_MATH_CONTEXT))
        child = fiber_create(w->stack, w->config.stack_bytes, task, w);
    if(!child) w->error = errno ? errno : ENOMEM;
    sem_signal(&w->started);
    if(!child) return NULL;

    for(;;) {
        if(sem_wait(&w->work) < 0) {
            w->error = errno;
            break;
        }
        {
            irq_disable_scoped();
            if(w->stopping) break;
            w->current = w->queue[w->head];
            if(++w->head == w->config.depth) w->head = 0;
            --w->count;
        }
        /* An explicit yield inside a handler never consumes a second message. */
        w->handling = true;
        do {
            if(fiber_switch(child) < 0) {
                w->error = errno;
                break;
            }
            if(!w->handling) break;
            kfiber_state_t state = fiber_get_state(child);
            if(state == KFIBER_STATE_FINISHED) break;
            /* There is no sibling dispatcher on this worker. Resume a
               parked handler with an error so it can unwind its own wait. */
            if(state == KFIBER_STATE_WAITING)
                _fiber_cancel_wait(child, game_worker_stopping(w) ? ECANCELED : EDEADLK);
            else
                thd_pass();
        } while(true);
        if(w->error || game_worker_stopping(w)) break;
    }
    fiber_destroy(child);
    return NULL;
}

static void dispose(game_worker_t *w) {
    sem_destroy(&w->work);
    sem_destroy(&w->started);
    free(w->stack);
    free(w);
}

game_worker_t *game_worker_create(const char *label, const game_worker_config_t *c) {
    if(!c || !c->handle || irq_inside_int()) {
        errno = EINVAL;
        return NULL;
    }
    size_t depth = c->depth ? c->depth : 4;
    size_t size = c->stack_bytes ? c->stack_bytes : 8192;
    if(depth > (SIZE_MAX - sizeof(game_worker_t)) / sizeof(game_worker_message_t) ||
       size < KOS_FIBER_STACK_MIN || size > SIZE_MAX - 31) {
        errno = EINVAL;
        return NULL;
    }
    game_worker_t *w = calloc(1, sizeof(*w) + depth * sizeof(*w->queue));
    if(!w) return NULL;
    w->config = *c;
    w->config.depth = depth;
    w->config.stack_bytes = (size + 31) & ~(size_t)31;
    w->stack = aligned_alloc(32, w->config.stack_bytes);
    if(!w->stack) {
        free(w);
        return NULL;
    }
    sem_init(&w->started, 0);
    sem_init(&w->work, 0);
    kthread_attr_t attr = {.label = label, .prio = c->priority, .stack_size = 8192};
    w->thread = thd_create_ex(&attr, dispatch, w);
    if(!w->thread || sem_wait(&w->started) < 0 || w->error) {
        int saved = w->error ? w->error : errno;
        if(w->thread) {
            game_worker_request_stop(w);
            thd_join(w->thread, NULL);
        }
        dispose(w);
        errno = saved;
        return NULL;
    }
    return w;
}

int game_worker_destroy(game_worker_t **worker) {
    if(!worker || !*worker || irq_inside_int()) return fail(EINVAL);
    game_worker_t *w = *worker;
    if(thd_get_current() == w->thread) return fail(EDEADLK);
    game_worker_request_stop(w);
    if(thd_join(w->thread, NULL) < 0) return -1;
    dispose(w);
    *worker = NULL;
    return 0;
}

/* KallistiOS ##version## */
#include <dc/pvr_game.h>
#include <kos/irq.h>
#include <kos/game_services.h>
#include <stdlib.h>

struct pvr_game {
    kthread_t *owner;
    pvr_game_config_t config;
    pvr_bank_frames_t *frames;
    fiber_service_executor_t *executor;
    game_worker_t *jobs[PVR_GAME_ROLES], *render;
    fiber_disc_t *disc;
    game_disc_task_t *task;
    pvr_game_update_fn update;
    void *input, *front, *back;
    uint64_t pending_generation, front_generation;
    int error;
    bool busy, complete, closing, ticking, started, disc_started, disc_stopped;
};

static int fail(int code) {
    errno = code;
    return -1;
}

static void *storage(size_t size) {
    if(!size || size > SIZE_MAX - 31) {
        errno = EINVAL;
        return NULL;
    }
    return aligned_alloc(32, (size + 31) & ~(size_t)31);
}

static void prepare(game_worker_t *self, game_worker_message_t msg, void *data) {
    (void)msg;
    pvr_game_t *g = data;
    int rc = g->config.prepare.work(self, g->input, g->back);
    irq_disable_scoped();
    g->error = rc;
    g->complete = true;
}

#define PRESET(type) sizeof(((type *)0)->stack)
static int setup(pvr_game_t *g) {
    static const size_t sizes[PVR_GAME_ROLES] = {
        PRESET(game_simulation_t), PRESET(game_animation_t), PRESET(game_stream_t),
        PRESET(game_audio_t), PRESET(game_save_t), PRESET(game_network_t)
    };
    pvr_game_config_t *c = &g->config;
    pvr_game_prepare_t *p = &c->prepare;
    static const char *const labels[PVR_GAME_ROLES] = {
        "[game-sim]", "[game-animation]", "[game-stream]",
        "[game-audio]", "[game-save]", "[game-network]"
    };
    for(unsigned i = 0; i < PVR_GAME_ROLES; ++i) {
        game_worker_config_t worker = c->services[i];
        if(!worker.handle) continue;
        if(!worker.stack_bytes) worker.stack_bytes = sizes[i];
        g->jobs[i] = game_worker_create(labels[i], &worker);
        if(!g->jobs[i]) return -1;
    }
    if(p->work) {
        g->input = storage(p->input_bytes);
        g->front = storage(p->output_bytes);
        g->back = storage(p->output_bytes);
        if(!g->input || !g->front || !g->back) return -1;
        game_worker_config_t render = {
            .handle = prepare, .data = g, .depth = 1, .priority = p->priority,
            .stack_bytes = p->stack_bytes ? p->stack_bytes : PRESET(game_animation_t)
        };
        g->render = game_worker_create("[game-prepare]", &render);
        if(!g->render) return -1;
    }
    if(!c->register_jobs) return 0;
    g->executor = fiber_service_executor_create_ex(KFIBER_ATTACH_MATH_CONTEXT);
    if(!g->executor || c->register_jobs(g->executor, c->data) < 0) return -1;
    return fiber_service_executor_start(g->executor, NULL);
}
#undef PRESET

int pvr_game_open(pvr_game_t **out, const pvr_game_config_t *config) {
    if(!out || *out || !config ||
       ((config->prepare.work == NULL) != (config->prepare.snapshot == NULL)))
        return fail(EINVAL);
    pvr_game_t *g = calloc(1, sizeof(*g));
    if(!g) return -1;
    *out = g;
    g->config = *config;
    g->owner = thd_get_current();
    if(pvr_bank_frames_open(&g->frames, &config->frames) < 0) goto error;
    if(config->disc_entry) {
        if(!fiber_attach() || fiber_main() != fiber_current()) goto error;
        g->task = storage(sizeof(*g->task));
        if(!g->task) goto error;
        g->task->fiber = NULL;
        g->disc = fiber_disc_create(config->disc_capacity ? config->disc_capacity : 2);
        if(!g->disc) goto error;
    }
    if(setup(g) < 0) goto error;
    g->started = true;
    return 0;
error:
    {
        int saved = errno;
        pvr_game_close(out);
        return fail(saved);
    }
}

int pvr_game_load(pvr_game_t *g, const char *path, const ovl_bank_catalog_t *catalog) {
    if(!g || g->owner != thd_get_current() || !g->started || g->closing)
        return fail(EINVAL);
    return pvr_bank_frames_load(g->frames, path, catalog);
}

int pvr_game_post(pvr_game_t *g, pvr_game_role_t role, uintptr_t tag, uintptr_t value) {
    if(!g || (unsigned)role >= PVR_GAME_ROLES) return fail(EINVAL);
    irq_disable_scoped();
    if(!g->started || g->closing) return fail(ECANCELED);
    if(!g->jobs[role]) return fail(ENOENT);
    return game_worker_post(g->jobs[role], tag, value);
}

static void release(pvr_game_t *g) {
    if(g->config.prepare.release)
        g->config.prepare.release(g->config.data, g->input);
    g->busy = false;
}

static int update_frame(void *data, const ovl_bank_token_t *token, pvr_bank_frame_t *frame) {
    pvr_game_t *g = data;
    pvr_game_prepare_t *p = &g->config.prepare;
    bool ready;
    {
        irq_disable_scoped();
        ready = g->complete;
        g->complete = false;
    }
    if(ready) {
        release(g);
        if(g->pending_generation == token->generation) {
            if(g->error) return fail(g->error);
            void *previous = g->front;
            g->front = g->back;
            g->back = previous;
            g->front_generation = token->generation;
        }
    }
    const void *front = g->front_generation == token->generation ? g->front : NULL;
    int rc = g->update(g, g->config.data, token, front, frame);
    if(rc <= 0 || !p->work || g->busy) return rc;
    int queued = p->snapshot(g->config.data, token, g->input);
    if(queued < 0) return -1;
    if(queued) {
        g->pending_generation = token->generation;
        g->busy = true;
        if(game_worker_post(g->render, 0, 0) < 0) {
            int saved = errno;
            release(g);
            return fail(saved);
        }
    }
    return rc;
}

static int step(pvr_game_t *g, pvr_game_update_fn update) {
    if(!g || !g->started || g->closing || g->owner != thd_get_current())
        return fail(EINVAL);
    if(g->ticking) return fail(EBUSY);
    g->ticking = true;
    g->update = update;
    int rc = -1;
    if(g->disc && !g->disc_started) {
        if(game_disc_start(g->task, g->disc, g->config.disc_entry, g->config.data) < 0) {
            g->ticking = false;
            return -1;
        }
        g->disc_started = true;
    }
    if(!g->task || !g->task->fiber || game_disc_poll(g->task) >= 0)
        rc = update ? pvr_bank_frames_tick(g->frames, update_frame, g)
                    : pvr_bank_frames_pump(g->frames);
    g->ticking = false;
    return rc;
}

int pvr_game_pump(pvr_game_t *g) {
    return step(g, NULL);
}

int pvr_game_tick(pvr_game_t *g, pvr_game_update_fn update) {
    return update ? step(g, update) : fail(EINVAL);
}

int pvr_game_run(pvr_game_t *g, pvr_game_update_fn update) {
    int rc;
    while((rc = pvr_game_tick(g, update)) > 0)
        if(rc == 2) thd_pass();
    return rc;
}

int pvr_game_close(pvr_game_t **game) {
    if(!game || !*game || (*game)->owner != thd_get_current()) return fail(EINVAL);
    pvr_game_t *g = *game;
    if(g->ticking) return fail(EBUSY);
    {
        irq_disable_scoped();
        g->closing = true;
    }
    /* Stop producers together. Add-ons remain available to finish work
       borrowed by a running game handler until its thread has joined. */
    for(unsigned i = 0; i < PVR_GAME_ROLES; ++i)
        game_worker_request_stop(g->jobs[i]);
    game_worker_request_stop(g->render);
    if(g->disc) {
        if(!g->disc_stopped) {
            if(fiber_disc_shutdown(g->disc) < 0) return -1;
            g->disc_stopped = true;
        }
        if(g->task->fiber) {
            int rc = game_disc_poll(g->task);
            if(rc < 0) return -1;
            if(!rc) return fail(EAGAIN);
        }
        if(fiber_disc_destroy(g->disc) < 0) return -1;
        g->disc = NULL;
    }
    for(unsigned i = 0; i < PVR_GAME_ROLES; ++i)
        if(g->jobs[i] && game_worker_destroy(&g->jobs[i]) < 0) return -1;
    if(g->render && game_worker_destroy(&g->render) < 0) return -1;
    if(g->executor) {
        if(fiber_service_executor_destroy(g->executor) < 0) return -1;
        g->executor = NULL;
    }
    if(g->busy) {
        g->ticking = true;
        release(g);
        g->ticking = false;
    }
    if(g->frames && pvr_bank_frames_close(&g->frames) < 0) return -1;
    free(g->task);
    free(g->input);
    free(g->front);
    free(g->back);
    free(g);
    *game = NULL;
    return 0;
}

/* KallistiOS ##version## */
#include <dc/sound/pack.h>
#include <kos/thread.h>
#include <errno.h>
#include <stdatomic.h>
#include <stdlib.h>

struct snd_loader {
    snd_pack_load_t job;
    snd_pack_t *target, staged;
    kthread_t *worker;
    size_t budget;
    atomic_int cancel, done;
    int error;
};

static int fail(int error) {
    errno = error;
    return -1;
}

static void *load(void *arg) {
    snd_loader_t *l = arg;
    while(!atomic_load(&l->cancel)) {
        errno = 0;
        int result = snd_pack_step(&l->job, &l->staged, l->budget);
        if(result < 0)
            l->error = errno ? errno : EIO;
        if(result)
            break;
        thd_pass();
    }
    atomic_store(&l->done, 1);
    return NULL;
}

static int start_loader(snd_loader_t **loader, snd_pack_t *pack, void *staging,
                     size_t capacity, uint32_t bytes, snd_asset_reader_t read,
                     void *user, size_t budget, bool project) {
    if(!loader || !pack || !budget)
        return fail(EINVAL);
    uintptr_t a = (uintptr_t)staging, b = (uintptr_t)pack->image;
    if(*loader || (pack->image && (a < b ? b-a < bytes : a-b < pack->size)))
        return fail(EBUSY);

    snd_loader_t *l = calloc(1, sizeof(*l));
    if(!l)
        return fail(ENOMEM);
    if(snd_pack_begin(&l->job, staging, capacity, bytes, read, user)) {
        free(l);
        return -1;
    }
    l->job.project = project;
    atomic_init(&l->cancel, 0);
    atomic_init(&l->done, 0);
    l->target = pack;
    l->budget = budget;
    l->worker = thd_create(false, load, l);
    if(!l->worker) {
        free(l);
        return fail(EAGAIN);
    }
    *loader = l;
    return 0;
}

int snd_loader_start(snd_loader_t **loader, snd_pack_t *pack, void *staging,
                     size_t capacity, uint32_t bytes, snd_asset_reader_t read,
                     void *user, size_t budget) {
    return start_loader(loader, pack, staging, capacity, bytes, read, user, budget, false);
}

int snd_loader_start_project(snd_loader_t **loader, snd_pack_t *pack, void *staging,
                     size_t capacity, uint32_t bytes, snd_asset_reader_t read,
                     void *user, size_t budget) {
    return start_loader(loader, pack, staging, capacity, bytes, read, user, budget, true);
}

static int finish(snd_loader_t **loader, int cancel) {
    if(!loader || !*loader)
        return fail(EINVAL);
    snd_loader_t *l = *loader;
    if(cancel)
        atomic_store(&l->cancel, 1);
    else if(!atomic_load(&l->done))
        return 0;
    if(l->worker && thd_join(l->worker, NULL))
        return fail(EAGAIN);
    l->worker = NULL;

    int error = l->error;
    if(atomic_load(&l->cancel))
        error = ECANCELED;
    else if(!error) {
        if(l->target->borrows)
            return fail(EBUSY);
        *l->target = l->staged;
    }
    free(l);
    *loader = NULL;
    if(cancel)
        return 0;
    return error ? fail(error) : 1;
}

int snd_loader_poll(snd_loader_t **loader) {
    return finish(loader, 0);
}

int snd_loader_cancel(snd_loader_t **loader) {
    return finish(loader, 1);
}

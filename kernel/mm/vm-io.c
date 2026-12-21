/* KallistiOS ##version##
   Optional workqueue adapter for the file pager. */
#include "vm-file-internal.h"
#include <kos/irq.h>
#include <kos/timer.h>
#include <kos/workqueue.h>
#include <stdlib.h>

struct vm_file_job {
    workqueue_job_t work;
    workqueue_t *queue;
    vm_file_t *file;
    size_t first, count;
    bool sync, cancelled, finished;
    vm_file_job_result_t result;
};

static bool job_cancelled(vm_file_job_t *job) {
    irq_disable_scoped();
    return job->cancelled;
}

static void vm_io_worker(workqueue_t *queue, workqueue_job_t *work) {
    vm_file_job_t *job = (vm_file_job_t *)work;
    vm_file_t *f = job->file;
    (void)queue;
    for(size_t i = 0; i < job->count; ++i) {
        if(job_cancelled(job)) {
            job->result.error = ECANCELED;
            break;
        }
        if(job->sync) {
            if(mutex_lock(&f->space->mutex) < 0) {
                job->result.error = errno;
                break;
            }
            if(vm_file_writeback_locked(f, i) < 0)
                job->result.error = errno;
            mutex_unlock(&f->space->mutex);
        }
        else if(vm_file_load(f, job->first + i, NULL, job, true) < 0)
            job->result.error = errno;
        if(job->result.error)
            break;
        ++job->result.completed;
    }
    /* The queue lock publishes these fields after callback return. */
    job->finished = true;
}

static int file_submit(vm_file_t *f, workqueue_t *queue, size_t first, size_t count,
                       bool sync, vm_file_job_t **out) {
    if(vm_caller() < 0)
        return -1;
    if(!f || !queue || !out || (sync && !f->device) ||
       (!sync && (!count || count > f->info.resident_limit ||
                  first > f->info.pages - count)))
        return vm_error(EINVAL);
    vm_file_job_t *job = calloc(1, sizeof(*job));
    if(!job)
        return vm_error(ENOMEM);
    job->work.cb = vm_io_worker;
    job->queue = queue;
    job->file = f;
    job->first = first;
    job->count = sync ? f->info.pages : count;
    job->sync = sync;
    if(mutex_lock(&f->space->mutex) < 0) {
        free(job);
        return -1;
    }
    int error = 0;
    if(f->job || f->syncing || f->info.loading_pages || f->demand_uses)
        error = EBUSY;
    else if(!sync && f->info.cancelled)
        error = ECANCELED;
    else {
        f->job = job;
        f->read_first = first;
        f->read_count = count;
        if(workqueue_enqueue_ex(queue, &job->work) < 0) {
            error = errno;
            f->job = NULL;
        }
    }
    mutex_unlock(&f->space->mutex);
    if(error) {
        free(job);
        return vm_error(error);
    }
    *out = job;
    return 0;
}

int vm_file_prefetch_async(vm_file_t *f, workqueue_t *queue,
                            size_t first, size_t count, vm_file_job_t **out) {
    return file_submit(f, queue, first, count, false, out);
}

int vm_file_sync_async(vm_file_t *f, workqueue_t *queue, vm_file_job_t **out) {
    return file_submit(f, queue, 0, 0, true, out);
}

int vm_file_job_poll(vm_file_job_t *job, vm_file_job_result_t *out) {
    if(vm_caller() < 0)
        return -1;
    if(!job || !out)
        return vm_error(EINVAL);
    workqueue_job_info_t state;
    if(workqueue_job_get_info(job->queue, &job->work, &state) < 0)
        return -1;
    if(state.queued || state.running || state.cancelling)
        return 0;
    /* A killed queue removes pending work without invoking its callback. */
    *out = job->finished ? job->result : (vm_file_job_result_t){.error = ECANCELED};
    return 1;
}

int vm_file_job_wait(vm_file_job_t *job, uint32_t timeout, vm_file_job_result_t *out) {
    if(vm_caller() < 0)
        return -1;
    if(thd_current && (thd_current->flags & THD_SERVICE_EXECUTOR))
        return vm_error(EDEADLK);
    uint64_t start = timer_ms_gettime64();
    for(;;) {
        int done = vm_file_job_poll(job, out);
        if(done)
            return done < 0 ? -1 : 0;
        if(timer_ms_gettime64() - start >= timeout)
            return vm_error(ETIMEDOUT);
        thd_sleep(1);
    }
}

int vm_file_job_cancel(vm_file_job_t *job) {
    if(vm_caller() < 0)
        return -1;
    if(!job)
        return vm_error(EINVAL);
    irq_disable_scoped();
    job->cancelled = true;
    return 0;
}

int vm_file_job_destroy(vm_file_job_t *job) {
    vm_file_job_result_t result;
    int done = vm_file_job_poll(job, &result);
    if(done <= 0)
        return done < 0 ? -1 : vm_error(EBUSY);
    vm_file_t *f = job->file;
    if(mutex_lock(&f->space->mutex) < 0)
        return -1;
    f->job = NULL;
    mutex_unlock(&f->space->mutex);
    free(job);
    return 0;
}

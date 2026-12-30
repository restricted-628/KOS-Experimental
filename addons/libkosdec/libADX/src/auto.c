/* Copyright (C) 2026 Joseph Black */
#include <kosdec/adx_auto.h>
#include <dc/vblank.h>
#include <kos/irq.h>
#include <errno.h>

static int fail(int error) {
    errno = error;
    return -1;
}

static int control(struct kosdec_adx_auto *s) {
    if(!s)
        return fail(EINVAL);
    if(irq_inside_int() || !thd_current)
        return fail(EPERM);
    if((thd_current->flags & THD_SERVICE_EXECUTOR) || thd_current == s->thread)
        return fail(EDEADLK);
    if(s->owner && s->owner != thd_current)
        return fail(EPERM);
    return 0;
}

/* Under IRQ exclusion. A pending wake is enough, ticks retain multiplicity. */
static void wake(struct kosdec_adx_auto *s) {
    if(sem_count(&s->wake) <= 0)
        sem_signal(&s->wake);
}

static void field(uint32_t event, void *context) {
    (void)event;
    struct kosdec_adx_auto *s = context;
    ++s->ticks;
    wake(s);
}

uint32_t kosdec_adx_auto_ticks(void *context) {
    const struct kosdec_adx_auto *s = context;
    return s->ticks;
}

static void *run(void *arg) {
    struct kosdec_adx_auto *s = arg;
    for(;;) {
        irq_mask_t old = irq_disable();
        bool wait = s->status.fields == s->ticks && !s->command && !s->stopping;
        irq_restore(old);
        bool timer = wait && sem_wait_timed(&s->wake, s->interval_ms) < 0 &&
                     errno == ETIMEDOUT;
        old = irq_disable();
        bool stop = s->stopping;
        bool tick = s->status.fields != s->ticks;
        kosdec_adx_auto_command command = s->command;
        void *argument = s->argument;
        irq_restore(old);
        if(stop)
            break;
        if(tick || timer) {
            if(tick)
                ++s->status.fields;
            else
                ++s->status.timers;
            if(s->visit(s->context, tick) < 0) {
                ++s->status.failures;
                if(!s->status.first_error)
                    s->status.first_error = errno ? errno : EIO;
            }
        }
        if(command) {
            int error = command(argument) < 0 ? (errno ? errno : EIO) : 0;
            old = irq_disable();
            if(s->reply)
                *s->reply = s->status;
            s->reply = NULL;
            s->command_error = error;
            s->command = NULL;
            s->argument = NULL;
            sem_signal(&s->done);
            irq_restore(old);
        }
    }
    return NULL;
}

static void release(struct kosdec_adx_auto *s) {
    sem_destroy(&s->done);
    sem_destroy(&s->wake);
    *s = (struct kosdec_adx_auto){0};
}

int kosdec_adx_auto_start(struct kosdec_adx_auto *s, kosdec_adx_auto_visit visit,
    void *context, uint32_t interval_ms) {
    if(control(s))
        return -1;
    if(s->owner)
        return fail(EBUSY);
    if(!visit)
        return fail(EINVAL);
    *s = (struct kosdec_adx_auto){.owner = thd_current, .visit = visit,
        .context = context, .interval_ms = interval_ms};
    sem_init(&s->wake, 0);
    sem_init(&s->done, 0);
    s->handler = vblank_handler_add(field, s);
    if(s->handler < 0) {
        int error = errno;
        release(s);
        return fail(error);
    }
    const kthread_attr_t attr = {.stack_size = 32768, .label = "KOSdec media"};
    s->thread = thd_create_ex(&attr, run, s);
    if(!s->thread) {
        int error = errno;
        vblank_handler_remove(s->handler);
        release(s);
        return fail(error ? error : ENOMEM);
    }
    return 0;
}

static int snapshot(void *argument) {
    (void)argument;
    return 0;
}

int kosdec_adx_auto_call(struct kosdec_adx_auto *s, kosdec_adx_auto_command command,
    void *argument, struct kosdec_adx_auto_status *status) {
    if(control(s))
        return -1;
    if(!s->thread || s->stopping || (!command && !status))
        return fail(EINVAL);
    irq_mask_t old = irq_disable();
    s->argument = argument;
    s->reply = status;
    s->command = command ? command : snapshot;
    wake(s);
    irq_restore(old);
    /* A wake interrupted by an unrelated event cannot end the loan. */
    while(sem_wait(&s->done) < 0) {}
    return s->command_error ? fail(s->command_error) : 0;
}

int kosdec_adx_auto_stop(struct kosdec_adx_auto *s, struct kosdec_adx_auto_status *status) {
    if(control(s))
        return -1;
    if(!s->thread)
        return fail(EINVAL);
    if(!s->stopping) {
        if(vblank_handler_remove(s->handler) < 0 && errno != ENOENT)
            return -1;
        irq_mask_t old = irq_disable();
        s->stopping = true;
        wake(s);
        irq_restore(old);
    }
    if(thd_join(s->thread, NULL))
        return fail(EBUSY);
    if(status)
        *status = s->status;
    release(s);
    return 0;
}

/* KallistiOS: optional scheduler and device tracing. */
#include <kos/ktrace.h>
#include <kos/irq.h>
#include <kos/thread.h>
#include <kos/timer.h>
#include <errno.h>

static kos_trace_t *active;

bool kos_trace_automatic(void) {
#ifdef KOS_ENABLE_TRACE
    return true;
#else
    return false;
#endif
}

int kos_trace_start(kos_trace_t *t, kos_trace_event_t *events, unsigned capacity) {
    if(!t || !events || !capacity || capacity > SIZE_MAX / sizeof(*events)) {
        errno = EINVAL;
        return -1;
    }
    irq_disable_scoped();
    if(active) {
        errno = EBUSY;
        return -1;
    }
    *t = (kos_trace_t){.events=events, .capacity=capacity};
    active = t;
    return 0;
}

int kos_trace_stop(kos_trace_t *t) {
    irq_disable_scoped();
    if(!t || active != t) {
        errno = EINVAL;
        return -1;
    }
    active = NULL;
    return 0;
}

static inline void record(kos_trace_kind_t kind, uint32_t value) {
    kos_trace_t *t = active;
    if(!t) return;

    kos_trace_event_t *e = &t->events[t->next];
    e->usec = timer_us_gettime64();
    e->tid = kind == KTRACE_THREAD ? (int)value : thd_current ? thd_current->tid : 0;
    e->kind = kind;
    e->value = value;
    if(++t->next == t->capacity) t->next = 0;
    if(t->used < t->capacity) ++t->used;
    ++t->total;
}

#ifdef KOS_ENABLE_TRACE
void kos_trace_record(kos_trace_kind_t kind, uint32_t value) {
    irq_disable_scoped();
    record(kind, value);
}
#endif

void kos_trace_mark(uint32_t tag) {
    irq_disable_scoped();
    record(KTRACE_USER, tag);
}

unsigned kos_trace_copy(const kos_trace_t *t, kos_trace_event_t *out,
                        unsigned limit, uint64_t *total) {
    uint64_t end;
    unsigned count, pos;
    if(!t || !out || !limit) return 0;
    {
        irq_disable_scoped();
        if(t != active) return 0;
        end = t->total;
        count = t->used < limit ? t->used : limit;
        pos = t->next < count ? t->capacity - count + t->next : t->next - count;
    }
    for(unsigned i = 0; i < count; ++i) {
        /* Bound IRQ latency to one record. A wrapped slot invalidates the batch. */
        irq_disable_scoped();
        if(t != active || t->total - end > t->capacity - count + i) return 0;
        out[i] = t->events[pos];
        if(++pos == t->capacity) pos = 0;
    }
    if(total) *total = end;
    return count;
}

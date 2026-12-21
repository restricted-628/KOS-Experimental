/* KallistiOS: optional, bounded system trace. */
#ifndef KOS_KTRACE_H
#define KOS_KTRACE_H
#include <kos/cdefs.h>
#include <stdint.h>
#include <stdbool.h>
__BEGIN_DECLS

typedef enum {
    KTRACE_THREAD, KTRACE_FIBER, KTRACE_VBLANK, KTRACE_MAPLE, KTRACE_PVR,
    KTRACE_USER, KTRACE_LANES
} kos_trace_kind_t;

typedef struct kos_trace_event {
    uint64_t usec;
    int tid;
    kos_trace_kind_t kind;
    /* Incoming thread ID, opaque incoming fiber identity, ASIC event or user tag. */
    uint32_t value;
} kos_trace_event_t;

typedef struct kos_trace {
    kos_trace_event_t *events;
    unsigned capacity, next, used;
    uint64_t total;
} kos_trace_t;

/* One owner thread starts, snapshots and stops. Keep storage private and
   alive until stop returns. Producers may mark from any thread or IRQ. */
bool kos_trace_automatic(void);
int kos_trace_start(kos_trace_t *trace, kos_trace_event_t *events, unsigned capacity);
int kos_trace_stop(kos_trace_t *trace);
void kos_trace_mark(uint32_t tag);
/* Newest records in chronological order, using a separate output buffer.
   Returns zero if inactive or overtaken by the writer during this snapshot. */
unsigned kos_trace_copy(const kos_trace_t *trace, kos_trace_event_t *out,
                        unsigned limit, uint64_t *total);

#ifdef KOS_ENABLE_TRACE
/* Internal scheduler and IRQ entry points only. */
struct timespec;
void kos_trace_switch(uint32_t tid, const struct timespec *now);
void kos_trace_record(kos_trace_kind_t kind, uint32_t value);
#endif
__END_DECLS
#endif

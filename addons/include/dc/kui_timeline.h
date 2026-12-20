/* KallistiOS: application-side trace viewer. */
#ifndef DC_KUI_TIMELINE_H
#define DC_KUI_TIMELINE_H
#include <dc/kui.h>
#include <kos/ktrace.h>
__BEGIN_DECLS

#define KUI_TRACE_SAMPLES 192
typedef struct kui_timeline {
    kui_window_t window;
    kui_control_t controls[6];
    const kos_trace_t *trace;
    kos_trace_event_t samples[KUI_TRACE_SAMPLES];
    unsigned count;
    uint64_t total;
} kui_timeline_t;

/* Initialize once per capture. Show window with kui_show and dismiss it
   before releasing the trace. Hold freezes only this view. */
void kui_timeline_init(kui_timeline_t *view, const kos_trace_t *trace);

__END_DECLS
#endif

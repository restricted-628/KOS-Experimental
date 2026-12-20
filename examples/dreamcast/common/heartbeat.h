/* Observe shared timer dispatch during a concurrent workload. */
#ifndef EXAMPLE_HEARTBEAT_H
#define EXAMPLE_HEARTBEAT_H

#include <kos/timer_event.h>
#include <stdio.h>

static bool heartbeat_tick(timer_event_t *timer, void *data) {
    (void)timer;
    (void)data;
    /* The dispatcher counts expirations and skipped periods for us. */
    return true;
}

static timer_event_t *heartbeat_start(void) {
    timer_event_t *timer = timer_event_create(heartbeat_tick, NULL);
    if(timer && timer_event_arm(timer, 20, 20) < 0) {
        timer_event_destroy(timer);
        return NULL;
    }
    return timer;
}

static int heartbeat_finish(timer_event_t *timer) {
    timer_event_info_t info;
    int rc = timer_event_cancel(timer);
    if(rc >= 0 && timer_event_get_info(timer, &info) == 0)
        printf("20 ms timer: %llu callbacks, %llu coalesced periods\n",
               (unsigned long long)info.expirations, (unsigned long long)info.overruns);
    else
        rc = -1;
    return timer_event_destroy(timer) < 0 || rc < 0 ? -1 : 0;
}

#endif

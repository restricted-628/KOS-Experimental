/* Copyright (C) 2026 Joseph Black */
#ifndef KOSDEC_ADX_AUTO_H
#define KOSDEC_ADX_AUTO_H
#include <kos/sem.h>
#include <kos/thread.h>
#include <kosdec/adx_group.h>
#include <kosdec/adx_compat_service.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Dreamcast only. Both callbacks run on the ordinary service thread. Return
   zero or -1 with errno. Keep callbacks bounded, with no blocking provider
   reads, renderer calls, or waits for the control thread. */
typedef int (*kosdec_adx_auto_visit)(void *context, bool vblank);
typedef int (*kosdec_adx_auto_command)(void *argument);

struct kosdec_adx_auto_status {
    uint32_t fields, timers, failures;
    int first_error;
};

/* Zero-init before first start. Keep storage and callback targets stable.
   Only the starting thread may call or stop. While running, use call for
   ALL access to players, collection and provider state owned by this thread. */
struct kosdec_adx_auto {
    kthread_t *owner, *thread;
    semaphore_t wake, done;
    int handler;
    volatile uint32_t ticks;
    uint32_t interval_ms;
    bool stopping;
    kosdec_adx_auto_visit visit;
    void *context;
    kosdec_adx_auto_command command;
    void *argument;
    struct kosdec_adx_auto_status *reply;
    int command_error;
    struct kosdec_adx_auto_status status;
};

/* One visit per real field. A nonzero millisecond interval also permits
   timer visits between fields. Zero disables timer visits. No device,
   decoder, filesystem or executor initialization. */
int kosdec_adx_auto_start(struct kosdec_adx_auto *, kosdec_adx_auto_visit,
    void *context, uint32_t interval_ms);
/* Synchronous command. The argument is borrowed until return. A NULL
   command with a non-NULL status requests just a snapshot. Visit failures
   accumulate separately from the return value of the command. */
int kosdec_adx_auto_call(struct kosdec_adx_auto *, kosdec_adx_auto_command,
    void *argument, struct kosdec_adx_auto_status *status);
/* Remove the hook and join. Returns ownership to caller on success.
   Does not stop players or retire output, providers, or executor fibers.
   Keep everything alive and retry on failure. */
int kosdec_adx_auto_stop(struct kosdec_adx_auto *, struct kosdec_adx_auto_status *status);
/* Optional player clock reader. Counts IRQs even during a long visit.
   Use only within a single service lifetime. */
uint32_t kosdec_adx_auto_ticks(void *service);

static inline int kosdec_adx_auto_group(void *context, bool vblank) {
    struct kosdec_adx_group *group = (struct kosdec_adx_group *)context;
    struct kosdec_adx_group_result result;
    (void)vblank;
    return kosdec_adx_group_poll(group, group ? group->capacity : 0, &result);
}

static inline int kosdec_adx_auto_compat(void *context, bool vblank) {
    struct kosdec_adx_compat_service *service = (struct kosdec_adx_compat_service *)context;
    struct kosdec_adx_compat_result result;
    return vblank ? kosdec_adx_compat_exec_vsync(service, &result)
                  : kosdec_adx_compat_exec_server(service, &result);
}
#ifdef __cplusplus
}
#endif
#endif

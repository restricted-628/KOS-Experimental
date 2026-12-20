#pragma once
#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stdlib.h>

typedef pthread_t kthread_t;
extern int fail_join;
static inline kthread_t *thd_create(bool detached, void *(*run)(void *), void *arg) {
    kthread_t *t = malloc(sizeof(*t));
    if(!t || detached || pthread_create(t, NULL, run, arg)) {
        free(t);
        return NULL;
    }
    return t;
}

static inline int thd_join(kthread_t *t, void **result) {
    if(fail_join || pthread_join(*t, result))
        return -1;
    free(t);
    return 0;
}

static inline void thd_pass(void) {
    sched_yield();
}

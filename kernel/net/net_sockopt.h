/* Shared KOS socket options. Callers hold the protocol's socket lock. */
#ifndef KOS_NET_SOCKOPT_H
#define KOS_NET_SOCKOPT_H

#include <sys/time.h>
#include <limits.h>
#include <kos/timer.h>

struct net_options {
    int error, receive_ms, send_ms;
    bool reuse, broadcast, keepalive;
};

/* Zero disables the timeout. Round positive submillisecond waits up. */
static inline bool net_set_timeout(int *ms, const void *value, socklen_t len) {
    struct timeval t;
    if(len != sizeof(t))
        return false;
    memcpy(&t, value, sizeof(t));
    if(t.tv_sec < 0 || t.tv_sec > INT_MAX / 1000 ||
       t.tv_usec < 0 || t.tv_usec >= 1000000)
        return false;
    unsigned n = (unsigned)t.tv_sec * 1000 + (t.tv_usec + 999) / 1000;
    if(n > INT_MAX)
        return false;
    *ms = n;
    return true;
}

static inline void net_get_timeout(int ms, void *value, socklen_t *len) {
    struct timeval t = { .tv_sec = ms / 1000, .tv_usec = ms % 1000 * 1000 };
    if(*len > sizeof(t))
        *len = sizeof(t);
    memcpy(value, &t, *len);
}

static inline uint64_t net_deadline(int ms) {
    return ms ? timer_ms_gettime64() + ms : 0;
}

/* A wakeup for another reader must not restart the timeout. */
static inline int net_wait(condvar_t *cv, mutex_t *lock, uint64_t deadline) {
    if(!deadline)
        return cond_wait(cv, lock);
    uint64_t now = timer_ms_gettime64();
    if(now < deadline) {
        int rv = cond_wait_timed(cv, lock, (int)(deadline - now));
        if(rv == 0 || errno != ETIMEDOUT)
            return rv;
    }
    errno = EWOULDBLOCK;
    return -1;
}
#endif

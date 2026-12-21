/* KallistiOS ##version##

   poll.c
   Copyright (C) 2012 Lawrence Sebald

*/

#include <poll.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/queue.h>

#include <kos/fs.h>
#include <kos/irq.h>
#include <kos/timer.h>
#include <kos/mutex.h>
#include <kos/cond.h>

struct poll_int {
    LIST_ENTRY(poll_int) entry;
    struct pollfd *fds;
    uintptr_t *keys;
    nfds_t nfds;
    int nmatched;
    condvar_t cv;
};

LIST_HEAD(polllist, poll_int) poll_list;

static mutex_t mutex = MUTEX_INITIALIZER;

/* dup() aliases share a socket. An event may arrive in IRQ context, so
   compare the saved identities without looking up or following handles. */
void __poll_socket_event(uintptr_t key, short event) {
    struct poll_int *i;
    nfds_t j;
    short mask;

    if(mutex_lock_irqsafe(&mutex))
        /* XXXX: Uhh... this is bad... */
        return;

    /* Look through the list of poll fds for any that match */
    LIST_FOREACH(i, &poll_list, entry) {
        for(j = 0; j < i->nfds; ++j) {
            if(i->keys[j] == key) {
                mask = i->fds[j].events | POLLERR | POLLHUP | POLLNVAL;
                if(event & mask) {
                    cond_signal(&i->cv);
                    break;
                }
            }
        }
    }

    mutex_unlock(&mutex);
}

int poll(struct pollfd fds[], nfds_t nfds, int timeout) {
    uintptr_t local[8];
    struct poll_int p = { .fds = fds, .nfds = nfds, .cv = COND_INITIALIZER };
    int tmp;
    nfds_t i;
    vfs_handler_t *hndl;
    void *hnd;

    if(mutex_lock_irqsafe(&mutex))
        return -1;

    uint64_t deadline = timeout > 0 ? timer_ms_gettime64() + timeout : 0;
    if(timeout && !irq_inside_int()) {
        p.keys = nfds <= 8 ? local : calloc(nfds, sizeof(*p.keys));
        if(!p.keys) {
            mutex_unlock(&mutex);
            return -1;
        }
    }

    /* Notifications are hints. A close and reuse of the address, or a
       competing reader, can invalidate readiness before we run. */
scan:
    p.nmatched = 0;
    for(i = 0; i < nfds; ++i) {
        hndl = fs_get_handler(fds[i].fd);
        hnd = fs_get_handle(fds[i].fd);
        if(p.keys)
            p.keys[i] = (uintptr_t)hnd;
        fds[i].revents = 0;

        /* If we didn't get one of these, then assume its a bad fd. */
        if(!hndl || !hnd) {
            fds[i].revents = POLLNVAL;
            ++p.nmatched;
            continue;
        }

        if(!hndl->poll) {
            /* Assume its a regular file if there's no poll method in the
               handler. */
            if(fds[i].events & (POLLRDNORM | POLLWRNORM)) {
                fds[i].revents |= (POLLRDNORM | POLLWRNORM) & fds[i].events;
                ++p.nmatched;
            }
        }
        else {
            if((fds[i].revents = hndl->poll(hnd, fds[i].events))) {
                ++p.nmatched;
            }
        }
    }

    /* If the user specified a 0 timeout, or we've already matched something,
       bail out now. */
    if(p.nmatched || !timeout) {
        tmp = p.nmatched;
        goto done;
    }

    /* We can't actually wait while we're in an interrupt, so if we got this far
       it is an error. */
    if(irq_inside_int()) {
        errno = EPERM;
        tmp = -1;
        goto done;
    }

    int wait = 0;
    if(timeout > 0) {
        uint64_t now = timer_ms_gettime64();
        if(now >= deadline) {
            tmp = 0;
            goto done;
        }
        wait = (int)(deadline - now);
    }
    LIST_INSERT_HEAD(&poll_list, &p, entry);
    tmp = errno;
    int rc = cond_wait_timed(&p.cv, &mutex, wait);
    LIST_REMOVE(&p, entry);
    if(!rc)
        goto scan;
    errno = tmp;
    tmp = 0;

done:
    mutex_unlock(&mutex);
    if(p.keys && p.keys != local)
        free(p.keys);
    return tmp;
}

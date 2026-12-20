/* KallistiOS ##version##
   Host loopback. Keep local packets off the device path and defer input until
   the sender drops its transport locks, as in NetBSD's looutput / pktqueue. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <kos/irq.h>
#include <kos/mutex.h>
#include "net_core.h"
#include "net_shutdown_internal.h"
#include "net_ipv4.h"
#include "net_ipv6.h"

netif_t net_loop_if = {
    .flags = NETIF_NOETH,
    .ip_addr = {127, 0, 0, 1},
    .netmask = {255, 0, 0, 0},
    .mtu = 65535,
    .mtu6 = 65535,
    .hop_limit = 64,
};

struct loop_packet {
    size_t size;
    uint8_t bytes[];
};

enum { LOOP_SLOTS = 32, LOOP_BYTES = 128 * 1024 };
static struct loop_packet *queue[LOOP_SLOTS];
static unsigned head, queued, used;
static mutex_t lock = MUTEX_INITIALIZER;

static void deliver(workqueue_t *wq, workqueue_job_t *job) {
    /* A new send may queue this job again after the final dequeue. Limit
       this invocation to its initial batch so timers cannot starve. */
    mutex_lock(&lock);
    unsigned batch = queued;
    mutex_unlock(&lock);
    while(batch--) {
        mutex_lock(&lock);
        if(net_shutdown_admission_closed()) {
            mutex_unlock(&lock);
            return;
        }
        struct loop_packet *packet = queue[head];
        head = (head + 1) % LOOP_SLOTS;
        if(--queued && !batch) {
            job->time_ms = 0;
            workqueue_enqueue(wq, job);
        }
        mutex_unlock(&lock);

        if(packet->bytes[0] >> 4 == 4)
            net_ipv4_input(&net_loop_if, packet->bytes, packet->size, NULL);
        else
            net_ipv6_input(&net_loop_if, packet->bytes, packet->size, NULL);

        mutex_lock(&lock);
        used -= packet->size;
        mutex_unlock(&lock);
        free(packet);
    }
}

static workqueue_job_t input_job = { .cb = deliver };

int net_loop_send(const void *header, size_t len, const uint8_t *data, size_t size) {
    if(irq_inside_int()) {
        errno = EWOULDBLOCK;
        return -1;
    }
    if(size > UINT16_MAX) {
        errno = EMSGSIZE;
        return -1;
    }
    mutex_lock_scoped(&lock);
    if(net_shutdown_admission_closed() || !net_wq) {
        errno = ENETDOWN;
        return -1;
    }
    if(queued == LOOP_SLOTS || size + len > LOOP_BYTES - used) {
        errno = ENOBUFS;
        return -1;
    }
    struct loop_packet *packet = malloc(sizeof(*packet) + len + size);
    if(!packet) {
        errno = ENOBUFS;
        return -1;
    }
    packet->size = len + size;
    memcpy(packet->bytes, header, len);
    if(size)
        memcpy(packet->bytes + len, data, size);
    if(!queued) {
        input_job.time_ms = 0;
        if(workqueue_enqueue_ex(net_wq, &input_job) < 0) {
            free(packet);
            return -1;
        }
    }
    queue[(head + queued++) % LOOP_SLOTS] = packet;
    used += packet->size;
    return 0;
}

/* Called after admission closes and the network worker has joined. */
void net_loop_shutdown(void) {
    mutex_lock_scoped(&lock);
    while(queued)
        free(queue[(head + --queued) % LOOP_SLOTS]);
    head = used = 0;
}

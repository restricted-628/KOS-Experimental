/* KallistiOS ##version##

   Keep slow PIO and device waits off both the game and protocol timer threads.
   Allocate only for an active adapter. A busy slot owns its bytes until the
   callback finishes or its worker has been joined.
*/
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <kos/irq.h>
#include "tx_queue.h"

enum { TX_SLOTS = 4 };
struct eth_tx_slot {
    workqueue_job_t job;
    eth_tx_queue_t *queue;
    int len;
    uint8_t data[1514];
};

static void transmit(workqueue_t *worker, workqueue_job_t *job) {
    struct eth_tx_slot *slot = (struct eth_tx_slot *)job;
    eth_tx_queue_t *q = slot->queue;
    (void)worker;

    mutex_lock(&q->output);
    q->write(slot->data, slot->len);
    mutex_unlock(&q->output);

    mutex_lock(&q->lock);
    slot->len = 0;
    mutex_unlock(&q->lock);
}

int eth_tx_open(eth_tx_queue_t *q) {
    mutex_lock_scoped(&q->lock);
    if(q->closing) {
        errno = EBUSY;
        return -1;
    }
    if(q->worker)
        return 0;

    q->slots = calloc(TX_SLOTS, sizeof(*q->slots));
    if(!q->slots)
        return -1;
    q->worker = workqueue_create();
    if(!q->worker) {
        free(q->slots);
        q->slots = NULL;
        return -1;
    }
    thd_set_label(workqueue_get_thread(q->worker), "ethernet-tx");
    return 0;
}

int eth_tx_submit(eth_tx_queue_t *q, const uint8_t *data, int len, int blocking) {
    if(!data || len <= 0 || (size_t)len > sizeof(q->slots->data))
        return NETIF_TX_ERROR;
    if(irq_inside_int())
        return NETIF_TX_AGAIN;

    if(blocking) {
        mutex_lock_scoped(&q->output);
        {
            mutex_lock_scoped(&q->lock);
            if(!q->worker || q->closing)
                return NETIF_TX_ERROR;
        }
        return q->write(data, len);
    }

    if(mutex_trylock(&q->lock))
        return NETIF_TX_AGAIN;
    int rc = NETIF_TX_AGAIN;
    if(!q->worker || q->closing)
        rc = NETIF_TX_ERROR;
    else {
        for(unsigned i = 0; i < TX_SLOTS; ++i) {
            struct eth_tx_slot *slot = &q->slots[i];
            if(slot->len)
                continue;
            memcpy(slot->data, data, len);
            slot->len = len;
            slot->queue = q;
            slot->job.cb = transmit;
            slot->job.time_ms = 0;
            if(workqueue_enqueue_ex(q->worker, &slot->job) == 0)
                rc = NETIF_TX_OK;
            else
                slot->len = 0;
            break;
        }
    }
    mutex_unlock(&q->lock);
    return rc;
}

int eth_tx_close(eth_tx_queue_t *q) {
    if(irq_inside_int()) {
        errno = EPERM;
        return -1;
    }
    {
        mutex_lock_scoped(&q->lock);
        if(!q->worker)
            return 0;
        if(q->joining || workqueue_get_thread(q->worker) == thd_get_current()) {
            errno = EBUSY;
            return -1;
        }
        q->joining = q->closing = true;
    }
    workqueue_kill(q->worker);
    /* Also drain a synchronous writer before the driver stops the device. */
    mutex_lock_scoped(&q->output);
    mutex_lock_scoped(&q->lock);
    if(workqueue_get_thread(q->worker)) {
        q->joining = false;
        errno = EBUSY;
        return -1;
    }
    workqueue_destroy(q->worker);
    q->worker = NULL;
    free(q->slots);
    q->slots = NULL;
    q->joining = q->closing = false;
    return 0;
}

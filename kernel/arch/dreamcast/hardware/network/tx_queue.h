/* Private transmit admission for Ethernet adapters with sleeping PIO paths. */
#ifndef KOS_DC_ETH_TX_QUEUE_H
#define KOS_DC_ETH_TX_QUEUE_H

#include <kos/net.h>
#include <kos/mutex.h>
#include <kos/workqueue.h>

typedef int (*eth_write_t)(const uint8_t *data, int len);

typedef struct {
    mutex_t lock;
    mutex_t output;
    struct eth_tx_slot *slots;
    workqueue_t *worker;
    eth_write_t write;
    bool closing, joining;
} eth_tx_queue_t;

#define ETH_TX_INITIALIZER(fn) { .lock = MUTEX_INITIALIZER, .output = MUTEX_INITIALIZER, .write = (fn) }

int eth_tx_open(eth_tx_queue_t *queue);
int eth_tx_close(eth_tx_queue_t *queue);
int eth_tx_submit(eth_tx_queue_t *queue, const uint8_t *data, int len, int blocking);

#endif

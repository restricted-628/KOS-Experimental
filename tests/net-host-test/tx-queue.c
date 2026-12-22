/* Check the sleeping Ethernet drivers' shared TX queue without a device. */
#include <kos.h>
#include <stdio.h>
#include <string.h>
#include "../../kernel/arch/dreamcast/hardware/network/tx_queue.h"

KOS_INIT_FLAGS(INIT_DEFAULT);
#define CHECK(x) do { if(!(x)) { printf("FAIL %d\n", __LINE__); return 1; } } while(0)
static semaphore_t gate = SEM_INITIALIZER(0), done = SEM_INITIALIZER(0);
static uint8_t output[8];
static unsigned count;

static int write_frame(const uint8_t *data, int len) {
    sem_wait(&gate);
    if(count < sizeof(output))
        output[count++] = len == 64 ? data[63] : 0;
    sem_signal(&done);
    return NETIF_TX_OK;
}

static eth_tx_queue_t queue = ETH_TX_INITIALIZER(write_frame);

int main(void) {
    uint8_t packet[64] = {0};
    CHECK(!eth_tx_open(&queue));
    for(unsigned i = 1; i <= 4; ++i) {
        packet[63] = i;
        CHECK(eth_tx_submit(&queue, packet, sizeof(packet), NETIF_NOBLOCK) == NETIF_TX_OK);
    }
    memset(packet, 0, sizeof(packet));
    CHECK(eth_tx_submit(&queue, packet, sizeof(packet), NETIF_NOBLOCK) == NETIF_TX_AGAIN);
    for(unsigned i = 1; i <= 4; ++i) {
        sem_signal(&gate);
        CHECK(!sem_wait_timed(&done, 1500));
        CHECK(output[i - 1] == i);
    }
    CHECK(!eth_tx_close(&queue));
    CHECK(eth_tx_submit(&queue, packet, sizeof(packet), NETIF_NOBLOCK) == NETIF_TX_ERROR);
    CHECK(!eth_tx_open(&queue));
    sem_signal(&gate);
    CHECK(eth_tx_submit(&queue, packet, sizeof(packet), NETIF_BLOCK) == NETIF_TX_OK);
    CHECK(!eth_tx_close(&queue) && count == 5);
    puts("RESULT: PASS (owned TX buffers)");
    return 0;
}

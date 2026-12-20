/* KallistiOS ##version##

   speedtest.c
   Copyright (C) 2025 Paul Cercueil
*/

#include <stdio.h>
#include <stdint.h>

#include <dc/dmac.h>
#include <arch/timer.h>
#include <kos/irq.h>
#include <dc/pvr.h>
#include <kos/genwait.h>

#define ARRAY_SIZE(x) (sizeof(x) ? sizeof(x) / sizeof((x)[0]) : 0)

#define BUF_SIZE (1024 * 1024)

static alignas(32) char buf1[BUF_SIZE];
static alignas(32) char buf2[BUF_SIZE];

static void dma_done(void *d)
{
    *(uint64_t *)d = timer_us_gettime64();
    genwait_wake_all(d);
}

static dma_config_t dma_cfg = {
    .channel = DMA_CHANNEL_1,
    .request = DMA_REQUEST_AUTO_MEM_TO_MEM,
    .unit_size = DMA_UNITSIZE_32BYTE,
    .src_mode = DMA_ADDRMODE_INCREMENT,
    .dst_mode = DMA_ADDRMODE_INCREMENT,
    .transmit_mode = DMA_TRANSMITMODE_BURST,
    .callback = dma_done,
};

static uint64_t
do_dma_transfer(unsigned int test, pvr_ptr_t vram1, pvr_ptr_t vram2)
{
    uint64_t before, after = 0;

    int rc;
    irq_disable_scoped();

    before = timer_us_gettime64();

    switch (test) {
    case 0:
        /* RAM to RAM */
        rc = dma_transfer(&dma_cfg,
                 dma_map_dst(buf1, BUF_SIZE),
                 dma_map_src(buf2, BUF_SIZE),
                 BUF_SIZE, &after);
        break;
    case 1:
        /* RAM to VRAM */
        rc = dma_transfer(&dma_cfg,
                 hw_to_dma_addr((uintptr_t)vram1),
                 dma_map_src(buf2, BUF_SIZE),
                 BUF_SIZE, &after);
        break;
    case 2:
        /* VRAM to RAM */
        rc = dma_transfer(&dma_cfg,
                 dma_map_dst(buf1, BUF_SIZE),
                 hw_to_dma_addr((uintptr_t)vram1),
                 BUF_SIZE, &after);
        break;
    case 3:
        /* VRAM to VRAM */
        rc = dma_transfer(&dma_cfg,
                 hw_to_dma_addr((uintptr_t)vram1),
                 hw_to_dma_addr((uintptr_t)vram2),
                 BUF_SIZE, &after);
        break;
    case 4:
        /* RAM to VRAM using SQs */
        pvr_txr_load(buf1, vram1, BUF_SIZE);

        return timer_us_gettime64() - before;
    case 5:
        /* RAM to 64-bit VRAM using PVR DMA */
        rc = pvr_txr_load_dma(buf1, vram1, BUF_SIZE,
                 0, dma_done, &after);
        break;
    case 6:
        /* RAM to 32-bit VRAM using PVR DMA */
        rc = pvr_dma_transfer(buf1, (uintptr_t)vram1, BUF_SIZE,
                 PVR_DMA_VRAM32, 0,
                 dma_done, &after);
        break;
    default:
        return 0;
    }

    /* A rejected transfer will never wake the caller. */
    if (rc < 0)
        return 0;
    while (*(volatile uint64_t *)&after == 0)
        genwait_wait(&after, "IRQ wait", 0);

    return after - before;
}

static const char * const test_lbl[] = {
    "DMAC, RAM to RAM:   ",
    "DMAC, RAM to VRAM:  ",
    "DMAC, VRAM to RAM:  ",
    "DMAC, VRAM to VRAM: ",
    "PVR SQs:            ",
    "PVR DMA, 64-bit:    ",
    "PVR DMA, 32-bit:    ",
};

int main(int argc, char **argv)
{
    pvr_ptr_t vram, vram2;
    enum { trials = 5 };
    int result = 0;

    if (pvr_init_defaults() < 0)
        return 1;
    vram = pvr_mem_malloc(BUF_SIZE);
    vram2 = pvr_mem_malloc(BUF_SIZE);
    if (!vram || !vram2) {
        result = 1;
        goto done;
    }

    printf("%u transfers per path, %u bytes each, including setup\n", trials, BUF_SIZE);
    unsigned first = 0;
#ifdef PVR_ONLY
    /* Some emulators deliver a channel 2 interrupt for the channel 1
       memory test. Keep the PVR comparisons independent of that path. */
    puts("PVR only. Skipping four DMAC tests. Emulator rates are not hardware rates.");
    first = 4;
#endif
    for (unsigned i = first; i < ARRAY_SIZE(test_lbl); i++) {
        uint64_t total_us = 0;
        for (unsigned n = 0; n < trials; ++n) {
            uint64_t elapsed = do_dma_transfer(i, vram, vram2);
            if (!elapsed) {
                printf("%sno measurement\n", test_lbl[i]);
                result = 1;
                break;
            }
            total_us += elapsed;
        }
        if (result)
            break;
        float mib = (float)BUF_SIZE * trials / (1024 * 1024);
        printf("%s%.2f MiB/s (%llu us)\n", test_lbl[i],
               mib * 1000000.0f / total_us, (unsigned long long)total_us);
    }
done:
    if (vram)
        pvr_mem_free(vram);
    if (vram2)
        pvr_mem_free(vram2);
    if (pvr_shutdown() < 0)
        result = 1;
    return result;
}

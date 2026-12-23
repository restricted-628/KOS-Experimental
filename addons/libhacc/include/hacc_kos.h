/* KallistiOS ##version##
   Select the KOS pass implementation before HACC's relative includes. */
#if defined(_arch_dreamcast) && !defined(HACC_CORE_PASS_H)
#define HACC_CORE_PASS_H

#include <kos.h>
#include <hacc/core/types.h>
#include <sh4der_pvrx.h>
#include <sh4der_tilecut.h>

#define HACC_CFG2_565_NODITHER 1u
#define HACC_NS_PER_US 1000u

typedef enum hacc_rtt_fault {
    HACC_RTT_FAULT_NONE, HACC_RTT_FAULT_WAIT, HACC_RTT_FAULT_TILE_TABLE
} hacc_rtt_fault_t;

typedef struct hacc_rtt_pass {
    pvr_render_ticket_t ticket; /* Valid after a successful finish. */
    bool begun;
    hacc_rtt_fault_t fault;
    uint64_t t_submit_0, t_submit_1;
} hacc_rtt_pass_t;

/* Reserve stride * (height + HACC_PVR021_GUARD_ROWS) RGB565 pixels. */
static inline bool hacc_rtt_begin(sh4der_tilecut_t *cut, hacc_rtt_pass_t *pass,
                                  pvr_ptr_t target, uint32_t width, uint32_t height,
                                  uint32_t stride, uint32_t cols, uint32_t rows) {
    if(!pass)
        return false;
    /* The caller may pass an uninitialized stack object. Only the window
       knows whether this is a duplicate begin on the current pass. */
    pass->begun = cut && cut->pass_id == (uintptr_t)pass;
    pass->fault = HACC_RTT_FAULT_NONE;
    if(pass->begun)
        return false;
    pass->ticket.id = PVR_RENDER_ID_INVALID;
    if(!width || !height || height > UINT32_MAX - HACC_PVR021_GUARD_ROWS ||
       (width - 1) / 32 >= cols || (height - 1) / 32 >= rows ||
       !sh4der_tilecut_begin(cut, cols, rows))
        return false;

    pass->t_submit_0 = timer_us_gettime64();
    if(pvr_hacc_begin_rgb565(cut, target, width, height + HACC_PVR021_GUARD_ROWS, stride) < 0) {
        sh4der_tilecut_end(cut);
        return false;
    }
    cut->pass_id = (uintptr_t)pass;
    pass->begun = true;
    return true;
}

static inline bool hacc_rtt_end(sh4der_tilecut_t *cut, hacc_rtt_pass_t *pass,
                                uint32_t *cpu_us, uint32_t *gpu_us) {
    pvr_stats_t stats;
    if(cpu_us)
        *cpu_us = 0;
    if(gpu_us)
        *gpu_us = 0;
    if(!pass || !pass->begun)
        return pass && pass->fault == HACC_RTT_FAULT_NONE;

    if(!cut || cut->pass_id != (uintptr_t)pass)
        return false;
    pass->begun = false;
    int result = pvr_hacc_finish_tracked(&pass->ticket);
    pass->t_submit_1 = timer_us_gettime64();
    if(result < 0 || sh4der_pvrx_wait_idle() != 0) {
        cut->pass_id = 0;
        pass->fault = HACC_RTT_FAULT_WAIT;
        return false;
    }
    if(sh4der_tilecut_end(cut)) {
        pass->fault = HACC_RTT_FAULT_TILE_TABLE;
        return false;
    }
    if(cpu_us)
        *cpu_us = (uint32_t)(pass->t_submit_1 - pass->t_submit_0);
    if(gpu_us && !pvr_get_stats(&stats))
        *gpu_us = (uint32_t)(stats.rnd_last_time / HACC_NS_PER_US);
    return true;
}
#endif

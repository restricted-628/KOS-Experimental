/* KallistiOS ##version##
   PVRX transfers share KOS's Holly PVR-DMA owner, including final poll. */
#include <kos.h>
#include <errno.h>
#include <dc/pvr/pvr_readback.h>
#include <sh4der/sh4der_pvrx.h>

static pvr_readback_id_t pending;
static bool claimed;
static uint32_t copied, refused;

void sh4der_pvrx_dma_claim(int on) {
    claimed = on != 0;
}

static int start(pvr_ptr_t vram, void *ram, uint32_t bytes, int area, bool upload) {
    uintptr_t addr = (uintptr_t)vram;
    if(pending) {
        errno = EBUSY;
        return -1;
    }
    if((area != SH4DER_PVRX_AREA_32 && area != SH4DER_PVRX_AREA_64) ||
       !((addr >= PVR_RAM_BASE && addr - PVR_RAM_BASE < 0x800000u) ||
         (addr >= PVR_RAM_INT_BASE && addr - PVR_RAM_INT_BASE < 0x800000u))) {
        errno = EINVAL;
        return -1;
    }
    uintptr_t base = area == SH4DER_PVRX_AREA_32 ? PVR_RAM_BASE : PVR_RAM_INT_BASE;
    return pvr_vram_dma_begin((pvr_ptr_t)(base | (addr & 0x7fffff)), ram,
                              bytes, upload, &pending);
}

int sh4der_pvrx_vram_download_start(void *dst, pvr_ptr_t src, uint32_t bytes, int area) {
    return start(src, dst, bytes, area, false);
}

int sh4der_pvrx_vram_upload_start(pvr_ptr_t dst, const void *src, uint32_t bytes, int area) {
    return start(dst, (void *)src, bytes, area, true);
}

/* A deadline or a failed claim release cannot return storage. Even the
   legacy void end calls must leave the ID available for another poll. */
static int poll_copy(void) {
    if(!pending)
        return 1;
    int result = pvr_readback_poll(pending);
    if(result == 1 || (result < 0 && errno == EIO))
        pending = 0;
    return result;
}

int sh4der_pvrx_vram_download_busy(void) {
    poll_copy();
    return pending != 0;
}

int sh4der_pvrx_vram_upload_busy(void) {
    return sh4der_pvrx_vram_download_busy();
}

void sh4der_pvrx_vram_download_end(void) {
    if(!poll_copy())
        errno = EINPROGRESS;
}

void sh4der_pvrx_vram_upload_end(void) {
    sh4der_pvrx_vram_download_end();
}

static int copy(pvr_ptr_t vram, void *ram, uint32_t bytes, int area, bool upload,
                int mode, uint32_t timeout_us) {
    if(claimed || (mode != SH4DER_PVRX_END_POLL && mode != SH4DER_PVRX_END_IRQ)) {
        errno = claimed ? EBUSY : EINVAL;
        return -1;
    }
    if(start(vram, ram, bytes, area, upload))
        return -1;
    uint64_t begin = timer_us_gettime64();
    int result;
    while(!(result = poll_copy())) {
        if(timer_us_gettime64() - begin >= timeout_us) {
            errno = ETIMEDOUT;
            return -1;
        }
        if(mode == SH4DER_PVRX_END_IRQ)
            thd_pass();
    }
    return result == 1 ? 0 : -1;
}

int sh4der_pvrx_vram_download(void *dst, pvr_ptr_t src, uint32_t bytes, int area,
                             int mode, uint32_t timeout_us) {
    return copy(src, dst, bytes, area, false, mode, timeout_us);
}

int sh4der_pvrx_vram_upload(pvr_ptr_t dst, const void *src, uint32_t bytes, int area,
                           uint32_t timeout_us) {
    return copy(dst, (void *)src, bytes, area, true, SH4DER_PVRX_END_IRQ, timeout_us);
}

int sh4der_pvrx_txr_upload(pvr_ptr_t dst, const void *src, uint32_t bytes) {
    if(sh4der_pvrx_wait_idle() ||
       sh4der_pvrx_vram_upload(dst, src, bytes, SH4DER_PVRX_AREA_64,
                              SH4DER_PVRX_DMA_US)) {
        ++refused;
        return -1;
    }
    ++copied;
    return 0;
}

void sh4der_pvrx_txr_counts(uint32_t *ok, uint32_t *failed) {
    if(ok)
        *ok = copied;
    if(failed)
        *failed = refused;
}

int sh4der_pvrx_txr_clear(pvr_ptr_t dst, uint32_t bytes) {
    pvr_pipeline_status_t status;
    uintptr_t offset = (uintptr_t)dst - PVR_RAM_INT_BASE;
    if(!sh4der_pvrx_dma_ok(dst, bytes) || offset >= 0x800000u || bytes > 0x800000u - offset) {
        errno = EINVAL;
        return -1;
    }
    if(pvr_get_pipeline_status(&status))
        return -1;
    if(status.scene_active || status.dma_busy || status.ta_busy || status.render_busy) {
        errno = EBUSY;
        return -1;
    }
    pvr_sq_set32(dst, 0, bytes, PVR_DMA_VRAM64);
    return 0;
}

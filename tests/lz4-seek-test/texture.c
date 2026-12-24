/* KallistiOS ##version##
   Exercise two packed PVM images from /cd through PVR DMA and readback.
   Texture IDs 7 and 8 must be 256x256 twiddled RGB565 without mipmaps. */
#include <kos.h>
#include <dc/pvr_texture_archive.h>
#include <kos/lz4_seek_iso.h>
#include <errno.h>
#include <stdlib.h>
#include <stdalign.h>
#include <stdio.h>
#include <string.h>

#define IMAGE_BYTES (256 * 256 * 2)
static alignas(32) uint8_t stack[8192], data[2][IMAGE_BYTES], copy[IMAGE_BYTES];
static uint8_t directory[1024];

static int start_image(lz4_seek_iso_t *s, const pvr_txr_archive_t *archive,
                       unsigned index) {
    uint32_t offset;
    size_t bytes;
    if(pvr_txr_archive_range(archive, 7 + index, &offset, &bytes) ||
       bytes != IMAGE_BYTES)
        return -1;
    return lz4_seek_iso_start(s, offset, data[index], bytes);
}

/* Once accepted, the source and reservation remain live through destruction.
   The game would keep the published pin through its last render ticket. */
static int upload(lz4_seek_iso_t *s, const pvr_txr_archive_t *archive,
                  pvr_txr_residency_t *cache, unsigned index, bool *reading) {
    pvr_txr_archive_entry_t entry;
    pvr_txr_residency_handle_t handle;
    pvr_txr_surface_t *surface;
    pvr_txr_request_t *request;
    pvr_txr_request_status_t status;
    unsigned id = 7 + index;

    if(pvr_txr_archive_finish(archive, id, data[index], IMAGE_BYTES, &entry) ||
       pvr_txr_residency_reserve(cache, id, &handle, &surface))
        return -1;
    if(pvr_txr_archive_upload_async(&entry, surface, &request))
        goto abort;

    /* Queue the next read into separate RAM before waiting on this upload. */
    if(index == 0 && !start_image(s, archive, 1))
        *reading = true;
    int rc = pvr_txr_request_wait(request, 0, &status);
    while(pvr_txr_request_destroy(request) < 0) {
        if(errno != EBUSY)
            abort(); /* Invalid request lifetime in this test. */
        thd_pass();
    }
    if(rc || status.state != PVR_TXR_REQUEST_COMPLETE ||
       pvr_txr_residency_publish(cache, handle))
        goto abort;

    int bad = pvr_txr_surface_readback(surface, copy, sizeof(copy)) ||
              memcmp(copy, data[index], sizeof(copy));
    if(pvr_txr_residency_unpin(cache, handle))
        return -1;
    return bad ? -1 : 0;
abort:
    pvr_txr_residency_abort(cache, handle);
    return -1;
}

static int test(lz4_seek_iso_t *s) {
    pvr_txr_archive_t archive;
    pvr_txr_residency_t cache;
    pvr_txr_residency_slot_t slots[2];
    pvr_txr_surface_t surfaces[2], prototype;
    if(pvr_txr_archive_open(&archive, lz4_seek_iso_read_at, s,
                            lz4_seek_iso_size(s), directory, sizeof(directory), NULL) ||
       pvr_txr_surface_init(&prototype, 256, 256, PVR_TXR_SURFACE_RGB565,
                            PVR_TXR_SURFACE_TWIDDLED, false) ||
       pvr_txr_residency_init(&cache, slots, surfaces, 2, &prototype))
        return -1;

    bool reading = !start_image(s, &archive, 0);
    unsigned done = 0;
    while(reading) {
        int rc;
        while(!(rc = lz4_seek_iso_poll(s)))
            thd_pass();
        reading = false;
        if(rc < 0 || upload(s, &archive, &cache, done, &reading))
            break;
        ++done;
    }
    if(reading) {
        lz4_seek_iso_cancel(s);
        while(!lz4_seek_iso_poll(s))
            thd_pass();
    }
    return pvr_txr_residency_destroy(&cache) || done != 2 ? -1 : 0;
}

int main(void) {
    int failed = 1;
    file_t fd = fs_open("/cd/level.kls", O_RDONLY);
    if(fd == FILEHND_INVALID)
        goto done;
    if(pvr_init_defaults())
        goto close_file;
    fiber_service_executor_t *executor = fiber_service_executor_create();
    if(!executor)
        goto shutdown;
    lz4_block_service_t *decoder = lz4_block_service_add(executor, stack,
        sizeof(stack), LZ4_BLOCK_DECODE, 1, 65536, 0);
    if(decoder && !fiber_service_executor_start(executor, NULL)) {
        lz4_seek_iso_t *s = lz4_seek_iso_open_packed(fd, 0, fs_total(fd), decoder, 1000);
        if(s) {
            failed = test(s);
            if(lz4_seek_iso_close(s))
                failed = 1;
        }
    }
    if(fiber_service_executor_destroy(executor) ||
       (decoder && lz4_block_service_destroy(decoder)))
        failed = 1;
shutdown:
    pvr_shutdown();
close_file:
    fs_close(fd);
done:
    printf("RESULT: %s (KLZS PVM VRAM readback)\n", failed ? "FAIL" : "PASS");
    return failed != 0;
}

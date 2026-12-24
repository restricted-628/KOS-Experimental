/* KallistiOS ##version##
   Direct ISO9660 reads of native PVM textures. */
#ifndef __DC_PVR_TEXTURE_ARCHIVE_ISO_H
#define __DC_PVR_TEXTURE_ARCHIVE_ISO_H

#include <dc/pvr_texture_archive.h>
#include <dc/fs_iso9660.h>

__BEGIN_DECLS

/** Read an image packed with --direct into an unused native texture surface.
    Use a dedicated /cd descriptor. base is zero for a standalone PVM or Chunk file, or
    the sector-aligned byte offset of its uncompressed member in this file.
    The embedded PVM offset is added automatically.
    The file and archive must match. The destination must exclusively own
    entry.dma_bytes, including padding. The read changes the file cursor.
    No staging, conversion, palette change or publication occurs here.
    Returns 0 after an exact transfer or -1 with errno set. */
int pvr_txr_archive_read_vram(const pvr_txr_archive_t *archive, uint16_t id,
                              file_t fd, uint32_t base,
                              const pvr_txr_surface_t *surface);

/** Submit the same transfer. NULL means submission failed. The caller owns
    the returned disc request. Preserve the destination and serialize access
    to the descriptor until retirement, including after timeout or cancel.
    Publish only after successful completion of exactly entry.dma_bytes and
    successful cdrom_request_destroy(). */
cdrom_request_t *pvr_txr_archive_read_vram_async(
    const pvr_txr_archive_t *archive, uint16_t id, file_t fd, uint32_t base,
    const pvr_txr_surface_t *surface, uint32_t timeout_ms);

__END_DECLS
#endif

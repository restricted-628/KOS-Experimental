/* KallistiOS ##version##
   Direct ISO9660 reads of native PVM textures. */
#include <dc/pvr_texture_archive_iso.h>
#include <errno.h>
#include <stdio.h>

static int fail(int error) {
    errno = error;
    return -1;
}

static int prepare(const pvr_txr_archive_t *archive, uint16_t id, file_t fd,
                   uint32_t base, const pvr_txr_surface_t *surface) {
    pvr_txr_archive_entry_t entry;
    if(pvr_txr_archive_find(archive, id, &entry) < 0)
        return -1;
    if(!entry.dma_bytes || fs_iso9660_get_backend() != FS_ISO9660_BACKEND_DIRECT)
        return fail(ENOTSUP);
    if(!surface || !surface->vram || ((uintptr_t)surface->vram & 31) || (base & 2047))
        return fail(EINVAL);
    if(surface->capacity < entry.dma_bytes)
        return fail(ENOSPC);

    /* Compare the live binding with the native layout. Never use a
       sampling address in place of the stored VQ codebook address. */
    const pvr_chunk_texture_image_t *image = &entry.image;
    if(surface->width != image->width || surface->height != image->height ||
       surface->format != image->format || surface->layout != image->layout ||
       surface->mipmapped != image->mipmapped ||
       surface->codebook_size != image->codebook_entries * 8u ||
       surface->codebook_size > image->data_size ||
       surface->data_size != image->data_size - surface->codebook_size ||
       surface->byte_size < image->data_size || surface->byte_size > entry.dma_bytes)
        return fail(EINVAL);

    ssize_t total = fs_total(fd);
    if(total < 0)
        return -1;
    if(base > (size_t)total || archive->source_offset > (size_t)total - base)
        return fail(EIO);
    base += archive->source_offset;
    if(archive->bytes > (size_t)total - base)
        return fail(EIO);
    off_t pos = base + entry.offset;
    off_t result = fs_seek(fd, pos, SEEK_SET);
    if(result < 0)
        return -1;
    if(result != pos)
        return fail(EIO);
    return (int)entry.dma_bytes;
}

int pvr_txr_archive_read_vram(const pvr_txr_archive_t *archive, uint16_t id,
                              file_t fd, uint32_t base,
                              const pvr_txr_surface_t *surface) {
    int bytes = prepare(archive, id, fd, base, surface);
    if(bytes < 0)
        return -1;
    ssize_t n = fs_iso9660_read_direct(fd, surface->vram, bytes / 2048);
    if(n < 0)
        return -1;
    return n == bytes ? 0 : fail(EIO);
}

cdrom_request_t *pvr_txr_archive_read_vram_async(
    const pvr_txr_archive_t *archive, uint16_t id, file_t fd, uint32_t base,
    const pvr_txr_surface_t *surface, uint32_t timeout_ms) {
    int bytes = prepare(archive, id, fd, base, surface);
    if(bytes < 0)
        return NULL;
    return fs_iso9660_read_direct_async(fd, surface->vram, bytes / 2048,
                                        timeout_ms, NULL, NULL);
}

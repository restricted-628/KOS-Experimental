/* KallistiOS ##version##
   Boot with direct.pvm and test.afs from archive-fixture in the disc root.
   Exercise GD DMA and retirement without reading texture memory on the CPU. */
#include <kos.h>
#include <dc/pvr_texture_archive_iso.h>
#include <kosdec/afs.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>

static uint8_t directory[4096];

static ptrdiff_t file_at(void *ctx, uint64_t pos, void *dst, size_t n) {
    file_t fd = *(file_t *)ctx;
    if(pos > INT32_MAX || fs_seek(fd, pos, SEEK_SET) != (off_t)pos)
        return -1;
    return fs_read(fd, dst, n);
}

static ptrdiff_t member_at(void *ctx, uint64_t pos, void *dst, size_t n) {
    struct kosdec_afs_member *member = ctx;
    size_t used;
    if(pos > member->bytes || kosdec_afs_read(member, pos, dst, n, &used))
        return -1;
    return used;
}

static void run(bool packed, bool chunk) {
    file_t fd = fs_open(packed ? "/cd/test.afs" : "/cd/direct.pvm", O_RDONLY);
    assert(fd != FILEHND_INVALID);
    ssize_t total = fs_total(fd);
    assert(total > 0);
    struct kosdec_afs afs;
    struct kosdec_afs_member member;
    pvr_txr_archive_t archive;
    uint32_t base = 0;
    if(packed) {
        assert(!kosdec_afs_open(&afs, file_at, &fd, total));
        assert(!kosdec_afs_find(&afs, chunk ? "mesh.chk" : "direct.pvm", &member));
        base = member.offset;
        assert(base && !(base & 2047));
        if(chunk)
            assert(!pvr_txr_archive_open_chunk(&archive, member_at, &member, member.bytes,
                                               directory, sizeof(directory), NULL));
        else
            assert(!pvr_txr_archive_open(&archive, member_at, &member, member.bytes,
                                         directory, sizeof(directory), NULL));
    }
    else {
        assert(!pvr_txr_archive_open(&archive, file_at, &fd, total,
                                     directory, sizeof(directory), NULL));
    }
    assert(archive.indexed && archive.count == 7);
    for(size_t i = 0; i < archive.count; ++i) {
        pvr_txr_archive_entry_t e;
        assert(!pvr_txr_archive_get(&archive, i, &e) && !e.image.data && e.dma_bytes);
        const pvr_chunk_texture_image_t *img = &e.image;
        pvr_txr_surface_t surface;
        assert(!pvr_chunk_texture_image_surface_init_native(img, &surface));
        assert(surface.byte_size <= e.dma_bytes);
        pvr_ptr_t dst = pvr_mem_malloc(e.dma_bytes);
        assert(dst);
        if(img->layout == PVR_TXR_SURFACE_VQ)
            assert(!pvr_txr_surface_bind_vq(&surface, dst, e.dma_bytes, img->width,
                img->height, img->format, img->codebook_entries, img->mipmapped));
        else
            assert(!pvr_txr_surface_bind(&surface, dst, e.dma_bytes, img->width,
                img->height, img->format, img->layout, img->mipmapped));

        uint16_t id = img->identifier;
        pvr_txr_surface_t small = surface;
        small.capacity = e.dma_bytes - 1;
        assert(pvr_txr_archive_read_vram(&archive, id, fd, base, &small) < 0 &&
               errno == ENOSPC);
        assert(!pvr_txr_archive_read_vram_async(&archive, id, fd, base + 1,
                                               &surface, 0) && errno == EINVAL);
        if(packed) {
            cdrom_request_t *request = pvr_txr_archive_read_vram_async(
                &archive, id, fd, base, &surface, 10000);
            assert(request);
            cdrom_request_status_t status;
            assert(!cdrom_request_wait(request, 0, &status));
            assert(status.state == CDROM_REQUEST_COMPLETE && !status.result &&
                   !status.error && status.data_bytes == e.dma_bytes &&
                   status.completed_bytes == e.dma_bytes &&
                   status.io_completed_bytes == e.dma_bytes);
            while(cdrom_request_destroy(request) < 0) {
                assert(errno == EBUSY);
                thd_pass();
            }
        }
        else
            assert(!pvr_txr_archive_read_vram(&archive, id, fd, base, &surface));
        assert(fs_tell(fd) == (off_t)(base + archive.source_offset + e.offset + e.dma_bytes));
        printf("PVM direct afs=%d chunk=%d id=%u offset=%lu bytes=%lu\n", packed, chunk, id,
               (unsigned long)e.offset, (unsigned long)e.dma_bytes);
        pvr_txr_surface_release(&surface);
        pvr_mem_free(dst);
    }
    assert(!fs_close(fd));
}

int main(void) {
    assert(!pvr_init_defaults());
    run(false, false);
    run(true, false);
    run(true, true);
    assert(!pvr_shutdown());
    puts("PVM direct standalone and AFS PASS");
    return 0;
}

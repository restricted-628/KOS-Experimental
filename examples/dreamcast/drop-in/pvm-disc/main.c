/* Boot the disc image. Only the PVM directory passes through main RAM. */
#include <kos.h>
#include <errno.h>
#include <dc/pvr_texture_archive_iso.h>

KOS_INIT_FLAGS(INIT_DEFAULT);

static ptrdiff_t read_at(void *context, uint64_t pos, void *dst, size_t bytes) {
    file_t fd = *(file_t *)context;
    if(pos > INT32_MAX || fs_seek(fd, pos, SEEK_SET) != (off_t)pos)
        return -1;
    return fs_read(fd, dst, bytes);
}

static int load_tile(file_t fd, pvr_txr_surface_t *tile) {
    /* This one-image direct archive reserves its first sector for metadata. */
    static uint8_t directory[2048];
    pvr_txr_archive_t archive;
    pvr_txr_archive_entry_t entry;
    ssize_t bytes = fs_total(fd);
    size_t needed = 0;
    if(bytes <= 0 || pvr_txr_archive_open(&archive, read_at, &fd, bytes,
            directory, sizeof(directory), &needed)) {
        printf("PVM directory needs %lu bytes, error %d\n", (unsigned long)needed, errno);
        return -1;
    }
    if(pvr_txr_archive_get(&archive, 0, &entry) || !entry.dma_bytes)
        return -1;

    /* This project packs an ordinary twiddled, non-paletted RGB565 image. */
    const pvr_chunk_texture_image_t *img = &entry.image;
    if(img->format != PVR_TXR_SURFACE_RGB565 || img->mipmapped ||
            img->layout != PVR_TXR_SURFACE_TWIDDLED)
        return -1;
    pvr_ptr_t dst = pvr_mem_malloc(entry.dma_bytes);
    if(!dst)
        return -1;
    if(pvr_txr_surface_bind(tile, dst, entry.dma_bytes, img->width,
            img->height, img->format, img->layout, false)) {
        pvr_mem_free(dst);
        return -1;
    }
    /* Synchronous direct transfer includes sector padding. Never read it back. */
    if(pvr_txr_archive_read_vram(&archive, img->identifier, fd, 0, tile)) {
        perror("PVM transfer");
        pvr_txr_surface_release(tile);
        pvr_mem_free(dst);
        return -1;
    }
    printf("PVM transferred %lu bytes into VRAM\n", (unsigned long)entry.dma_bytes);
    return 0;
}

static int draw(void *header) {
    static const pvr_vertex_t quad[] __attribute__((aligned(32))) = {
        {.flags=PVR_CMD_VERTEX, .x=160, .y=80, .z=1, .u=0, .v=0, .argb=0xffffffff},
        {.flags=PVR_CMD_VERTEX, .x=480, .y=80, .z=1, .u=1, .v=0, .argb=0xffffffff},
        {.flags=PVR_CMD_VERTEX, .x=160, .y=400, .z=1, .u=0, .v=1, .argb=0xffffffff},
        {.flags=PVR_CMD_VERTEX_EOL, .x=480, .y=400, .z=1, .u=1, .v=1, .argb=0xffffffff}
    };
    if(pvr_prim(header, sizeof(pvr_poly_hdr_t)))
        return -1;
    return pvr_prim(quad, sizeof(quad));
}

int main(void) {
    if(pvr_init_defaults())
        return 1;
    file_t fd = fs_open("/cd/tiles.pvm", O_RDONLY);
    pvr_txr_surface_t tile;
    int rc = fd == FILEHND_INVALID ? -1 : load_tile(fd, &tile);
    if(fd != FILEHND_INVALID)
        fs_close(fd);
    if(rc) {
        puts("Tile unavailable. Boot the disc with tiles.pvm in its root");
        pvr_shutdown();
        return 1;
    }

    pvr_poly_cxt_t context;
    pvr_poly_hdr_t header __attribute__((aligned(32)));
    pvr_render_ticket_t ticket;
    const pvr_frame_draw_t frame = {.opaque = draw, .data = &header};
    pvr_poly_cxt_txr(&context, PVR_LIST_OP_POLY, pvr_txr_surface_pvr_format(&tile),
                     tile.width, tile.height, tile.vram, PVR_FILTER_NONE);
    context.gen.culling = PVR_CULLING_NONE;
    pvr_poly_compile(&header, &context);
    rc = pvr_frame_submit(&frame, &ticket);
    if(rc < 0 || pvr_render_ticket_wait(&ticket, PVR_RENDER_STAGE_DISPLAYED, 1000))
        return 1;
    puts("PVM tile displayed");
    thd_sleep(3000);
    pvr_ptr_t dst = tile.vram;
    pvr_txr_surface_release(&tile);
    pvr_mem_free(dst);
    return pvr_shutdown() || rc;
}

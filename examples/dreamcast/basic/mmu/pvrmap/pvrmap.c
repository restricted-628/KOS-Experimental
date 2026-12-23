/* KallistiOS ##version##

   pvrmap.c
   (c)2002 Megan Potter
*/

#include <kos.h>

/* Map only the selected framebuffer into a private, uncached P0 view.
   INIT_MMU owns MMU startup and shutdown. */
KOS_INIT_FLAGS(INIT_DEFAULT | INIT_MMU | INIT_MALLOCSTATS);

#define VIEW_ADDR 0x10000000u

int main(void) {
    vid_framebuffer_info_t fb;
    if(!mmu_enabled() || mmu_cxt_current ||
       vid_set_mode_checked(DM_640x480, PM_RGB565) < 0 ||
       vid_get_framebuffer_info(VID_FRAMEBUFFER_DRAW, &fb) < 0)
        return 1;

    uintptr_t physical = (uintptr_t)fb.address & 0x1fffffffu;
    size_t offset = physical & (PAGESIZE - 1);
    size_t pages = (offset + fb.visible_bytes + PAGESIZE - 1) >> PAGESIZE_BITS;
    mmucontext_t *cxt = mmu_context_create(1);
    if(!cxt)
        return 1;
    if(mmu_page_map_ex(cxt, VIEW_ADDR >> PAGESIZE_BITS, physical >> PAGESIZE_BITS,
                       pages, MMU_ALL_RDWR, MMU_NO_CACHE, false, true) < 0) {
        mmu_context_destroy(cxt);
        return 1;
    }
    mmu_use_table(cxt);
    mmu_switch_context(cxt);

    uint16_t *vr = (uint16_t *)(VIEW_ADDR + offset);
    unsigned pitch = fb.stride_bytes / sizeof(*vr);
    for(unsigned y = 0; y < fb.height; y++) {
        for(unsigned x = 0; x < fb.width; x++) {
            uint8_t v = ((x * x + y * y) & 0xff);

            if(v >= 128)
                v = 127 - (v - 128);

            vr[y * pitch + x] = ((v >> 3) << 11)
                              | ((v >> 2) << 5)
                              | ((v >> 3) << 0);
        }
    }

    bfont_draw_str(vr + 20 * pitch + 20, pitch, 0, "Press START!");
    printf("Mapped %zu framebuffer pages at %p\n", pages, (void *)vr);
    mmu_use_table(NULL);
    mmu_context_destroy(cxt);

    /* Scanout uses VRAM directly and can continue after unmapping. */
    for(;;) {
        cont_snapshot_t pad;
        vid_waitvbl();
        maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
        if(dev && cont_get_snapshot(dev, &pad) == 0 && (pad.state.buttons & CONT_START))
            return 0;
    }
}

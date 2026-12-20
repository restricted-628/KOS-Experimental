/*  KallistiOS ##version##

    multibuffer.c
    Copyright (C) 2023 Donald Haase

*/

/*
    This example is based off a combination of the libdream video examples and 
    the bfont examples. It draws out four distinct framebuffers then rotates 
    between them until stopped.

 */

#include <stdlib.h>
#include <kos.h>

int main(int argc, char **argv) {
    vid_mode_t mode;
    if(vid_set_mode_checked(DM_640x480 | DM_MULTIBUFFER, PM_RGB565) < 0 ||
       vid_get_mode(&mode) < 0 || !mode.fb_count)
        return 1;

    /* Fill each configured slot once. Afterward only scanout changes. */
    for(unsigned i = 0; i < mode.fb_count; ++i) {
        vid_framebuffer_info_t fb;
        if(vid_get_framebuffer_info(i, &fb) < 0)
            return 1;
        uint16_t *pixels = fb.address;
        size_t pitch = fb.stride_bytes / sizeof(*pixels);
        for(unsigned y = 0; y < fb.height; ++y) {
            for(unsigned x = 0; x < fb.width; ++x) {
                unsigned c = (x ^ y) & 255;
                pixels[y * pitch + x] = ((c >> 3) << 11) | ((c >> 2) << 5)
                                      | ((i * 7) & 31);
            }
        }
        bfont_draw_str_fmt(pixels + pitch * BFONT_HEIGHT + 24, pitch, 1,
                           "Slot %u  Offset %08lx  Pitch %lu", i,
                           (unsigned long)fb.vram_offset, (unsigned long)fb.stride_bytes);
    }

    printf("Cycling %u framebuffer slots. START exits.\n", mode.fb_count);
    unsigned slot = 0;
    uint64_t next = 0;
    for(;;) {
        vid_waitvbl();
        maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
        cont_snapshot_t pad;
        if(dev && cont_get_snapshot(dev, &pad) == 0 && (pad.state.buttons & CONT_START))
            return 0;

        uint64_t now = timer_ms_gettime64();
        if(now >= next) {
            vid_flip(slot);
            slot = (slot + 1) % mode.fb_count;
            next = now + 1500;
        }
    }
}

/* KallistiOS ##version##

   minifont.c
   Copyright (C) 2020 Lawrence Sebald

   This is just a very quick and simple example of the minifont functionality.
   There's really not much to see here, to be perfectly honest, except for how
   simple it really is to use...
*/

#include <dc/video.h>
#include <dc/minifont.h>
#include <kos/thread.h>

int main(int argc, char **argv) {
    vid_framebuffer_info_t fb;
    if(vid_set_mode_checked(DM_640x480, PM_RGB565) < 0 ||
       vid_get_framebuffer_info(VID_FRAMEBUFFER_DRAW, &fb) < 0)
        return 1;

    uint16_t *pixels = fb.address;
    unsigned pitch = fb.stride_bytes / sizeof(*pixels);
    unsigned x, y, o;

    /* Draw a pattern on the screen. */
    for(y = 0; y < fb.height; y++) {
        for(x = 0; x < fb.width; x++) {
            int c = (x ^ y) & 255;
            pixels[y * pitch + x] = ((c >> 3) << 11)
                                  | ((c >> 2) << 5)
                                  | ((c >> 3) << 0);
        }
    }

    o = 20 * pitch + 20;

    /* Write the requisite line. */
    minifont_draw_str(pixels + o, pitch, "Hello, World!");

    /* Pause to see the results */
    thd_sleep(10 * 1000);

    return 0;
}

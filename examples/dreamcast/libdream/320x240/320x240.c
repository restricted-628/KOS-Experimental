#include <stdlib.h>
#include <kos.h>

#define W 320
#define H 240

int main(int argc, char **argv) {
    int x, y;

    /* Set the video mode */
    vid_framebuffer_info_t fb;
    if(vid_set_mode_checked(DM_320x240, PM_RGB565) < 0 ||
       vid_get_framebuffer_info(VID_FRAMEBUFFER_DRAW, &fb) < 0)
        return 1;
    uint16_t *pixels = fb.address;
    size_t pitch = fb.stride_bytes / sizeof(*pixels);
    printf("%ux%u, %lu bytes per row\n", fb.width, fb.height,
           (unsigned long)fb.stride_bytes);

    for(y = 0; y < fb.height; y++)
        for(x = 0; x < fb.width; x++) {
            int c = (x ^ y) & 255;
            pixels[y * pitch + x] = ((c >> 3) << 11)
                                  | ((c >> 2) << 5)
                                  | ((c >> 3) << 0);
        }

    for(y = 0; y < H; y += 24) {
        bfont_draw_str_fmt(pixels + y * pitch + 10, pitch, 0, "%d", y);
    }

    for(x = 0; x < W; x += 100) {
        bfont_draw_str_fmt(pixels + 10 * pitch + x, pitch, 0, "%d", x / 10);
    }

    puts("Press START to exit.");
    for(;;) {
        cont_snapshot_t pad;
        vid_waitvbl();
        maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
        if(dev && cont_get_snapshot(dev, &pad) == 0 && (pad.state.buttons & CONT_START))
            break;
    }

    return 0;
}


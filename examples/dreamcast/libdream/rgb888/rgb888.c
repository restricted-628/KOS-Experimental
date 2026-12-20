/* RGB0888 has one unused byte per pixel. RGB888P uses packed bytes. */

#include <kos.h>

int main(int argc, char **argv) {
    int x, y;

    /* Do initial setup */
    vid_framebuffer_info_t fb;
    if(vid_set_mode_checked(DM_640x480, PM_RGB0888) < 0 ||
       vid_get_framebuffer_info(VID_FRAMEBUFFER_DRAW, &fb) < 0)
        return 1;
    uint32_t *pixels = fb.address;
    size_t pitch = fb.stride_bytes / sizeof(*pixels);
    printf("%ux%u, %lu bytes per row\n", fb.width, fb.height,
           (unsigned long)fb.stride_bytes);

    for(y = 0; y < fb.height; y++)
        for(x = 0; x < fb.width; x++) {
            int c = (x ^ y) & 255;
            pixels[y * pitch + x] = (c << 16)
                                  | (c << 8)
                                  | (c << 0);
        }

    usleep(5 * 1000 * 1000);

    return 0;
}

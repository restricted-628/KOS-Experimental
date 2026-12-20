#include <kos.h>

int main(void) {
    uint32_t last_sample = 0;
    int c = 'M', x = 20, y = 20;

    if(vid_set_mode_checked(DM_640x480, PM_RGB565) < 0)
        return 1;
    puts("Move the mouse, scroll to change the glyph. START exits.");
    for(;;) {
        mouse_snapshot_t sample;
        cont_snapshot_t pad;
        thd_sleep(5);
        maple_device_t *cont = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
        if(cont && cont_get_snapshot(cont, &pad) == 0 && (pad.state.buttons & CONT_START))
            return 0;

        /* Motion is relative. Never apply one packet twice. */
        maple_device_t *mouse = maple_enum_type(0, MAPLE_FUNC_MOUSE);
        if(!mouse) {
            last_sample = 0;
            continue;
        }
        if(mouse_get_snapshot(mouse, &sample) < 0 || sample.sequence == last_sample)
            continue;
        last_sample = sample.sequence;
        if(!sample.state.dx && !sample.state.dy && !sample.state.dz)
            continue;
        x += sample.state.dx;
        y += sample.state.dy;
        c += sample.state.dz;
        if(x < 0) x = 0;
        if(y < 0) y = 0;
        if(x > 640 - 12) x = 640 - 12;
        if(y > 480 - 24) y = 480 - 24;
        if(c < 32) c = 126;
        if(c > 126) c = 32;
        vid_clear(0, 0, 0);
        bfont_draw(vram_s + y * 640 + x, 640, 0, c);
    }
}

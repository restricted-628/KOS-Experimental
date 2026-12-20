/* KallistiOS: per-frame Maple input for Conio clients. */
#include <dc/maple.h>
#include <dc/maple/keyboard.h>
#include <dc/maple/mouse.h>
#include "maple.h"

static int motion(int delta, int speed, int *remainder) {
    if(!speed) return delta;
    if(speed > 800) speed = 800;
    int scaled = delta*speed + *remainder;
    *remainder = scaled%100;
    return scaled/100;
}

void conio_maple_poll(conio_maple_t *state, conio_maple_frame_t *frame) {
    maple_device_t *device = maple_enum_type(0, MAPLE_FUNC_KEYBOARD);
    kbd_info_t info;
    mouse_snapshot_t mouse;

    *frame = (conio_maple_frame_t){0};
    if(device && kbd_get_info(device, &info) == 0) {
        for(unsigned i = 0; i < sizeof(frame->keys) / sizeof(frame->keys[0]); ++i) {
            int raw = kbd_queue_pop(device, false);
            if(raw == KBD_QUEUE_END)
                break;
            int key = conio_translate_key(raw, info.region);
            if(key >= 0)
                frame->keys[frame->count++] = key;
        }
    }

    device = maple_enum_type(0, MAPLE_FUNC_MOUSE);
    if(!device || mouse_get_snapshot(device, &mouse)) {
        frame->cancel = state->left;
        *state = (conio_maple_t){.speed=state->speed};
        return;
    }

    /* A port may be reused after detach with its sample counter restarted. */
    if(device != state->mouse || mouse.sequence < state->sequence) {
        frame->cancel = state->left;
        state->mouse = device;
        state->sequence = 0;
        state->right = false;
        state->remainder_x = state->remainder_y = 0;
    }
    if(mouse.sequence != state->sequence) {
        bool right = (mouse.state.buttons & MOUSE_RIGHTBUTTON) != 0;
        frame->dx = motion(mouse.state.dx, state->speed, &state->remainder_x);
        frame->dy = motion(mouse.state.dy, state->speed, &state->remainder_y);
        frame->wheel = mouse.state.dz;
        frame->back = right && !state->right;
        state->right = right;
        state->left = (mouse.state.buttons & MOUSE_LEFTBUTTON) != 0;
        state->sequence = mouse.sequence;
    }
    frame->down = state->left;
}

/* KallistiOS: optional Maple input for application-owned overlays. */
#ifndef CONIO_MAPLE_H
#define CONIO_MAPLE_H

#include <conio/canvas.h>
__BEGIN_DECLS

struct maple_device;

/* Zero-initialize once per input owner. Keep only while Maple is running. */
typedef struct conio_maple {
    const struct maple_device *mouse;
    uint32_t sequence;
    bool left, right;
    uint16_t speed; /* Mouse speed 1..800 percent. Zero defaults to 100. */
    int remainder_x, remainder_y;
} conio_maple_t;

typedef struct conio_maple_frame {
    int keys[16];               /* Translated keys in queue order. */
    unsigned count;
    int dx, dy, wheel;          /* Relative motion since the previous sample. */
    bool down;                  /* Left button held. */
    bool back;                  /* Right button pressed this update. */
    bool cancel;                /* Lost the source of a held press. */
} conio_maple_frame_t;

/* Poll once per update from one thread. Consumes the first keyboard's queue
   and samples the first mouse independently. Handle cancel before dispatching
   pointer input. Do not run a second keyboard reader on the same device. */
void conio_maple_poll(conio_maple_t *state, conio_maple_frame_t *frame);

__END_DECLS
#endif

/* Copy the palette into resident storage. Nothing points back into this slot. */
#include <stdint.h>

int overlay_entry(void *context) {
    uint32_t *colors = context;
    colors[0] = 0xff2677b0;
    colors[1] = 0xff9fe5ff;
    colors[2] = 0xefffb843;
    return 3;
}

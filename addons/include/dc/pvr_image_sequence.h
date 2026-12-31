/* Copyright (C) 2026 Joseph Black */
#ifndef KOS_PVR_IMAGE_SEQUENCE_H
#define KOS_PVR_IMAGE_SEQUENCE_H
#include <stdint.h>

typedef enum {
    PVR_IMAGE_ONCE, PVR_IMAGE_LOOP, PVR_IMAGE_PING_PONG
} pvr_image_repeat_t;

/* Supply elapsed frames on the game's clock. A held tick pauses, an arbitrary
   tick seeks. ONCE holds the final image. Empty sequences return UINT32_MAX. */
static inline uint32_t pvr_image_frame(uint32_t count, uint64_t tick,
                                       pvr_image_repeat_t repeat) {
    if(!count)
        return UINT32_MAX;
    if(count == 1)
        return 0;
    if(repeat == PVR_IMAGE_LOOP)
        return (uint32_t)(tick % count);
    if(repeat == PVR_IMAGE_PING_PONG) {
        uint64_t period = 2ull * (count - 1);
        uint64_t i = tick % period;
        return (uint32_t)(i < count ? i : period - i);
    }
    return tick < count ? (uint32_t)tick : count - 1;
}
#endif

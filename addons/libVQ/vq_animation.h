/* Copyright (C) 2026 Joseph Black */
#ifndef KOS_LIBVQ_ANIMATION_H
#define KOS_LIBVQ_ANIMATION_H
#include "vq_shared_dc.h"
#include <dc/pvr_image.h>
#include <dc/pvr_image_sequence.h>

/* Sample consecutive views of a packed group. A successful sample pins
   the group even if a later draw fails. Finish and retire via libVQ.
   Like vq_shared_dc_sample this returns zero or negative errno. */
static inline int vq_animation_sample(vq_shared_dc_t *group, size_t first,
    uint32_t count, uint64_t tick, pvr_image_repeat_t repeat, pvr_image_view_t *image) {
    if(!count || !image || (unsigned)repeat > PVR_IMAGE_PING_PONG ||
       first > SIZE_MAX - (count - 1))
        return -EINVAL;
    vq_shared_dc_view_t view;
    int rc = vq_shared_dc_sample(group, first + pvr_image_frame(count, tick, repeat), &view);
    if(rc)
        return rc;
    image->address = view.address;
    image->format = view.format;
    image->width = view.width;
    image->height = view.height;
    return 0;
}
#endif

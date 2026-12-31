/* Copyright (C) 2026 Joseph Black */
#ifndef KOS_PVR_IMAGE_EXTENT_H
#define KOS_PVR_IMAGE_EXTENT_H

/* For a validated texture axis of 1..1024 pixels. Storage and polygon
   extents differ for compact X32 surfaces. Never allocate from this value. */
static inline unsigned pvr_image_extent(unsigned pixels) {
    unsigned n = 8;
    while(n < pixels && n < 1024)
        n *= 2;
    return n;
}
#endif

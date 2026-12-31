/* Copyright (C) 2026 Joseph Black */
#include <kosdec/san_pvr.h>
#include <errno.h>

int kosdec_san_upload_async(const struct kosdec_san *s, uint32_t ordinal,
    const pvr_txr_surface_t *color, const pvr_txr_surface_t *mask,
    pvr_txr_request_t **request) {
    if(!request)
        return EINVAL;
    *request = NULL;
    struct kosdec_san_picture picture;
    int error = kosdec_san_get(s, ordinal, &picture);
    if(error)
        return error;
    if(!color || color->width != s->width || color->height != s->height ||
       ((uintptr_t)picture.color & 31) || !!picture.mask != !!mask)
        return EINVAL;
    size_t input;
    if(pvr_txr_surface_yuv_input_size(color, PVR_TXR_YUV420, &input) < 0)
        return errno;
    if(input != s->color_bytes)
        return EINVAL;
    if(mask) {
        if(mask->format != PVR_TXR_SURFACE_PAL8BPP ||
           mask->layout != PVR_TXR_SURFACE_TWIDDLED || mask->mip_levels != 1 ||
           mask->width < s->width || mask->height < s->height ||
           mask->byte_size != s->mask_bytes || mask->vram == color->vram)
            return EINVAL;
        if(pvr_txr_surface_upload(mask, picture.mask, s->mask_bytes, PVR_TXR_TRANSFER_SQ) < 0)
            return errno;
    }
    if(pvr_txr_surface_yuv_upload_async(color, PVR_TXR_YUV420, picture.color,
                                        input, request) < 0)
        return errno;
    return 0;
}

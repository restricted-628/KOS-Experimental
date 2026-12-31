/* Copyright (C) 2026 Joseph Black */
#ifndef KOSDEC_SAN_PVR_H
#define KOSDEC_SAN_PVR_H

#include <kosdec/san.h>
#include <dc/pvr.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Submit color to the hardware converter, with an optional blocking SQ
   upload of the twiddled PAL8 mask first. Supply an aligned animation,
   a matching YUV422 surface, and a mask surface exactly when present.
   Reserve both surfaces exclusively until completion and retire previous
   render tickets before reuse. Return zero or positive errno. On failure
   *request is NULL and the destination contents may have changed.
   On success wait for conversion and destroy the request before drawing.
   The caller owns stride, palette, blend and scene state. */
int kosdec_san_upload_async(const struct kosdec_san *animation, uint32_t ordinal,
    const pvr_txr_surface_t *color, const pvr_txr_surface_t *mask,
    pvr_txr_request_t **request);

#ifdef __cplusplus
}
#endif
#endif

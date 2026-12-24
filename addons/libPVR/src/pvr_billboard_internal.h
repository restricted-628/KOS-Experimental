/* KallistiOS ##version##

   pvr_billboard_internal.h
   Copyright (C) 2026 Joseph Black
*/

#ifndef PVR_BILLBOARD_INTERNAL_H
#define PVR_BILLBOARD_INTERNAL_H

#include <dc/pvr_sprite_geometry.h>
#include <sh4zam/shz_vector.h>
#include <float.h>
#include "../../host_math.h"

/* Independent axes are required, but skew and scale are valid. */
static inline int pvr_billboard_basis_valid(
        const pvr_sprite_billboard_basis_t *basis) {
    if(!basis || !KOS_HOST_FINITE(basis->x_axis.x) || !KOS_HOST_FINITE(basis->x_axis.y) ||
       !KOS_HOST_FINITE(basis->x_axis.z) || !KOS_HOST_FINITE(basis->y_axis.x) ||
       !KOS_HOST_FINITE(basis->y_axis.y) || !KOS_HOST_FINITE(basis->y_axis.z))
        return 0;

    shz_vec3_t x = shz_vec3_init(basis->x_axis.x, basis->x_axis.y,
                                 basis->x_axis.z);
    shz_vec3_t y = shz_vec3_init(basis->y_axis.x, basis->y_axis.y,
                                 basis->y_axis.z);
    float xx = shz_vec3_magnitude_sqr(x);
    float yy = shz_vec3_magnitude_sqr(y);
    float area_squared = shz_vec3_magnitude_sqr(shz_vec3_cross(x, y));

    return KOS_HOST_FINITE(xx) && xx > FLT_MIN && KOS_HOST_FINITE(yy) && yy > FLT_MIN &&
           KOS_HOST_FINITE(area_squared) && area_squared > FLT_MIN;
}

#endif

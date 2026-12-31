/* Copyright (C) 2026 Joseph Black */
#ifndef KOS_PVR_IMAGE_H
#define KOS_PVR_IMAGE_H
#include <dc/pvr.h>
#include <dc/pvr_image_extent.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>

/* A zero VRAM offset is valid. Borrowed sampling address and polygon dimensions, including any padding.
   Use the view returned by the texture owner for VQ and paletted images. */
typedef struct {
    pvr_ptr_t address;
    uint32_t format;
    unsigned width, height;
} pvr_image_view_t;

typedef enum {
    PVR_IMAGE_OPAQUE, PVR_IMAGE_TRANSLUCENT, PVR_IMAGE_ADDITIVE, PVR_IMAGE_MASKED
} pvr_image_blend_t;

/* Strip order TL, TR, BL, BR. Destination x/y and source u/v in pixels.
   z is the PVR reciprocal depth. Packed modulation and additive color. */
typedef struct {
    float x, y, z, u, v;
    uint32_t argb, oargb;
} pvr_image_point_t;

typedef struct {
    pvr_poly_hdr_t header;
    pvr_vertex_t vertices[4];
} pvr_image_packet_t;

typedef struct {
    pvr_image_packet_t packets[2];
    float u_scale[2], v_scale[2];
    pvr_list_t list;
    unsigned color;
} pvr_image_batch_t;

/* Populate one reserved PAL8 bank with a linear opacity ramp. Configure
   the global palette format as ARGB8888 before use, outside live scenes. */
static inline int pvr_image_mask_palette(unsigned bank) {
    if(bank > 3)
        return EINVAL;
    uint32_t colors[256];
    for(unsigned i = 0; i < 256; ++i)
        colors[i] = (uint32_t)i << 24;
    return pvr_set_pal_entries(256 * bank, colors, 256) < 0 ? errno : 0;
}

static inline void pvr_image_rect(pvr_image_point_t out[4], float x, float y,
    float width, float height, float z, float u, float v, float du, float dv,
    uint32_t argb, uint32_t oargb) {
    for(unsigned i = 0; i < 4; ++i) {
        pvr_image_point_t point = {x + ((i & 1) ? width : 0), y + (i >= 2 ? height : 0),
            z, u + ((i & 1) ? du : 0), v + (i >= 2 ? dv : 0), argb, oargb};
        out[i] = point;
    }
}

/* Compile once per texture pair. Supply valid PVR formats and an active
   matching stride. Masked draws require a presorted translucent list,
   premultiplied color and an opacity mask. The caller owns palette state,
   list capacity and both textures through render completion. */
static inline int pvr_image_prepare(pvr_image_batch_t *batch,
    const pvr_image_view_t *color, const pvr_image_view_t *mask,
    pvr_image_blend_t blend, pvr_filter_mode_t filter, int clamp) {
    if(!batch || !color || (unsigned)blend > PVR_IMAGE_MASKED ||
       (blend == PVR_IMAGE_MASKED) != !!mask ||
       (filter != PVR_FILTER_NONE && filter != PVR_FILTER_BILINEAR))
        return EINVAL;
    batch->list = blend == PVR_IMAGE_OPAQUE ? PVR_LIST_OP_POLY : PVR_LIST_TR_POLY;
    batch->color = mask ? 1 : 0;
    for(unsigned i = 0; i <= batch->color; ++i) {
        const pvr_image_view_t *view = i == batch->color ? color : mask;
        unsigned w = view->width, h = view->height;
        if(w < 8 || w > 1024 || (w & (w - 1)) ||
           h < 8 || h > 1024 || (h & (h - 1)))
            return EINVAL;
        batch->u_scale[i] = 1.0f / w;
        batch->v_scale[i] = 1.0f / h;
        pvr_poly_cxt_t poly;
        pvr_poly_cxt_txr(&poly, batch->list, view->format, w, h, view->address, filter);
        poly.gen.culling = PVR_CULLING_NONE;
        if(clamp)
            poly.txr.uv_clamp = PVR_UVCLAMP_UV;
        if(i == batch->color) {
            poly.gen.specular = true;
            if(mask || blend == PVR_IMAGE_ADDITIVE)
                poly.blend.dst = PVR_BLEND_ONE;
        }
        else {
            poly.depth.write = PVR_DEPTHWRITE_DISABLE;
            poly.blend.src = PVR_BLEND_ZERO;
        }
        pvr_poly_compile(&batch->packets[i].header, &poly);
    }
    return 0;
}

/* For games that already compiled a material, emit just its strip. */
static inline void pvr_image_vertices(pvr_vertex_t out[4], const pvr_image_point_t points[4],
    float u_scale, float v_scale, int mask) {
    for(unsigned i = 0; i < 4; ++i) {
        const pvr_image_point_t *src = &points[i];
        out[i].flags = i == 3 ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
        out[i].x = src->x;
        out[i].y = src->y;
        out[i].z = src->z;
        out[i].u = src->u * u_scale;
        out[i].v = src->v * v_scale;
        out[i].argb = src->argb;
        out[i].oargb = mask ? 0 : src->oargb;
    }
}

/* Packet construction is independent of scene ownership. Custom pass
   recorders can consume packets[0..color] together instead of list submission. */
static inline void pvr_image_build(pvr_image_batch_t *batch, const pvr_image_point_t points[4]) {
    for(unsigned pass = 0; pass <= batch->color; ++pass)
        pvr_image_vertices(batch->packets[pass].vertices, points,
            batch->u_scale[pass], batch->v_scale[pass], pass != batch->color);
}

/* Continue only immediately after a successful append of this same batch. */
static inline int pvr_image_append(pvr_image_batch_t *batch, int continued) {
    int continuation = continued && !batch->color;
    const void *data = continuation ? (const void *)batch->packets[0].vertices : batch->packets;
    size_t bytes = continuation ? sizeof(batch->packets[0].vertices) :
        (1 + batch->color) * sizeof(batch->packets[0]);
    if(pvr_list_prim(batch->list, data, bytes) < 0)
        return errno ? errno : EIO;
    return 0;
}

/* Append to buffered lists. A successful prefix is owned by the scene.
   Submit a mask and its color together. Return zero or positive errno.
   The optional count is in complete quads, including on error. */
static inline int pvr_image_draw(pvr_image_batch_t *batch,
    const pvr_image_point_t *points, size_t quads, size_t *submitted) {
    if(submitted)
        *submitted = 0;
    if(!batch || !points || !quads || quads > SIZE_MAX / (4 * sizeof(*points)))
        return EINVAL;
    for(size_t q = 0; q < quads; ++q) {
        pvr_image_build(batch, points + 4*q);
        int error = pvr_image_append(batch, q != 0);
        if(error)
            return error;
        if(submitted)
            *submitted = q + 1;
    }
    return 0;
}
#endif

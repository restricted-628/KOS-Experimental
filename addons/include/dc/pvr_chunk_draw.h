/* KallistiOS ##version## */
/** \file dc/pvr_chunk_draw.h
    \brief Default single-volume Chunk model and object drawing. */
#ifndef KOS_PVR_CHUNK_DRAW_H
#define KOS_PVR_CHUNK_DRAW_H

#include <dc/matrix3d.h>
#include <dc/pvr_chunk_binding.h>

__BEGIN_DECLS

/** One caller-owned renderer. Prefer static storage for the aligned scratch.
    No allocation or global state. Override the policy, lighting, admitted
    texture table or clip mode between draws. Borrowed lights and bindings
    must outlive the draw; submitted textures must survive render completion.
    Set workspace and capacity together for strips longer than 64 vertices.
    Do not share scratch across concurrent draws. */
typedef struct pvr_chunk_drawer {
    pvr_frustum_t camera;
    matrix_t view;
    pvr_lighting_extended_context_t lighting;
    pvr_chunk_render_policy_t policy;
    pvr_chunk_clip_policy_t clip;
    uint32_t features;
    pvr_chunk_texture_table_view_t textures;
    pvr_vertex_t *workspace;
    size_t capacity;
    pvr_vertex_t vertices[64] __attribute__((aligned(32)));
    pvr_vertex_t clipped[PVR_FRUSTUM_CLIP_MAX_VERTICES] __attribute__((aligned(32)));
} pvr_chunk_drawer_t;

/** Set a centered 60-degree vertical view from (0,0,4) toward the origin,
    +Y up, one white directional light, ambient fill and split clipping.
    Width and height are target pixels. Returns zero or -1 with errno. */
int pvr_chunk_drawer_init(pvr_chunk_drawer_t *drawer, unsigned width, unsigned height);

/** Replace camera and eye position. Projection centers are half the target
    dimensions. Near/far are positive eye-space distances. */
int pvr_chunk_drawer_camera(pvr_chunk_drawer_t *drawer,
                            const mat_lookat_desc_t *view,
                            const mat_perspective_desc_t *projection);

/** Draw only strips belonging to the current polygon list. Call in each
    applicable list. NULL world means identity. Models without normals use
    their original colors. Use the explicit policy API for bump materials.
    Returns zero or -1; already emitted geometry is not rolled back. */
int pvr_chunk_draw_model(pvr_chunk_drawer_t *drawer,
                         const pvr_chunk_model_view_t *model, const matrix_t *world);

/** As above, with a persistent vertex lookup plan for repeated draws. */
int pvr_chunk_draw_prepared(pvr_chunk_drawer_t *drawer,
                            const pvr_chunk_model_plan_t *plan, const matrix_t *world);

/** Draw a hierarchy in traversal order. Supply one scratch matrix per node.
    A NULL root is identity. Returns zero or -1 as for a model draw. */
int pvr_chunk_draw_object(pvr_chunk_drawer_t *drawer,
                          const pvr_chunk_hierarchy_t *object, const matrix_t *root,
                          matrix_t *worlds, size_t count);

__END_DECLS
#endif

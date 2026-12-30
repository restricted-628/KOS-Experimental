/* KallistiOS ##version## */
#include <dc/pvr_chunk_draw.h>
#include <dc/matrix.h>
#include <errno.h>
#include <string.h>

static const matrix_t identity = {
    {1,0,0,0}, {0,1,0,0}, {0,0,1,0}, {0,0,0,1}
};

int pvr_chunk_drawer_camera(pvr_chunk_drawer_t *d,
                            const mat_lookat_desc_t *eye,
                            const mat_perspective_desc_t *lens) {
    matrix_t view, projection;
    if(!d || !eye || !lens) {
        errno = EINVAL;
        return -1;
    }
    if(mat_lookat_build(&view, eye) || mat_perspective_build(&projection, lens))
        return -1;
    /* KOS perspective uses screen-down Y and W = 1 - eye-space Z. */
    projection[1][1] = -projection[1][1];
    if(mat_compose(&projection, &projection, &view) ||
       pvr_frustum_init(&d->camera, &projection, 0, 0,
                        2 * lens->x_center, 2 * lens->y_center,
                        lens->z_near + 1, lens->z_far + 1))
        return -1;
    memcpy(&d->view, &view, sizeof(view));
    d->lighting.view_position = eye->eye;
    return 0;
}

int pvr_chunk_drawer_init(pvr_chunk_drawer_t *d, unsigned width, unsigned height) {
    static const pvr_light_t key = {
        .kind = PVR_LIGHT_DIRECTIONAL, .source.direction = { -0.4f, 0.6f, 1 },
        .color = {1, 1, 1}, .intensity = 0.75f
    };
    const mat_lookat_desc_t eye = { .eye.z = 4, .up.y = 1 };
    const mat_perspective_desc_t lens = {
        width * 0.5f, height * 0.5f, 1.7320508f, 0.1f, 1000.0f
    };
    if(!d || !width || !height) {
        errno = EINVAL;
        return -1;
    }
    memset(d, 0, sizeof(*d));
    d->policy = PVR_CHUNK_RENDER_POLICY_DIFFUSE;
    d->clip = PVR_CHUNK_CLIP_SPLIT;
    d->lighting = (pvr_lighting_extended_context_t){
        .ambient = {0.25f, 0.25f, 0.25f}, .lights = &key,
        .light_count = 1, .specular_exponent = 8
    };
    return pvr_chunk_drawer_camera(d, &eye, &lens);
}

static int select_strip(const pvr_chunk_render_state_t *state,
                        const pvr_chunk_strip_view_t *strip, void *data) {
    pvr_chunk_render_policy_binding_t *binding = data;
    return pvr_chunk_material_binding_filter_strip(state, strip, binding->begin_strip_data);
}

static int shade(const pvr_chunk_render_state_t *state,
                 const pvr_chunk_vertex_attributes_t *attrs,
                 const pvr_chunk_strip_attributes_t *ref,
                 pvr_vertex_t *vertex, void *data) {
    if((attrs->present & PVR_CHUNK_VERTEX_ATTR_NORMAL) ||
       (ref->present & PVR_CHUNK_STRIP_ATTR_NORMAL))
        return pvr_chunk_render_policy_binding_prepare_vertex(state, attrs, ref, vertex, data);

    /* Preserve baked colors on mixed models without inventing normals. */
    pvr_chunk_render_policy_binding_t *binding = data;
    pvr_chunk_render_policy_t saved = binding->policy;
    binding->policy = PVR_CHUNK_RENDER_POLICY_UNLIT;
    int result = pvr_chunk_render_policy_binding_prepare_vertex(state, attrs, ref, vertex, data);
    binding->policy = saved;
    return result;
}

static int draw(pvr_chunk_drawer_t *d, const pvr_chunk_model_view_t *model,
                const pvr_chunk_model_plan_t *plan, const matrix_t *world) {
    pvr_chunk_render_policy_binding_t binding;
    pvr_chunk_material_binding_t material;
    pvr_poly_cxt_t context;
    pvr_geometry_sink_t sink;
    matrix_t view;
    pvr_list_t list = pvr_list_current();

    if(!d || !model || (list != PVR_LIST_OP_POLY && list != PVR_LIST_PT_POLY &&
                         list != PVR_LIST_TR_POLY)) {
        errno = EINVAL;
        return -1;
    }
    pvr_frustum_t frustum = d->camera;
    if(world && mat_compose(&frustum.object_to_screen, &d->camera.object_to_screen, world))
        return -1;
    if(!world)
        world = &identity;
    if((d->features & PVR_CHUNK_RENDER_POLICY_ENVIRONMENT_MAP) &&
       mat_compose(&view, &d->view, world))
        return -1;

    pvr_poly_cxt_col(&context, list);
    if(pvr_geometry_sink_init_current(&sink) ||
       pvr_chunk_material_binding_init(&material, &context, &d->textures, sink.kind))
        return -1;
    const pvr_chunk_render_policy_config_t config = {
        .policy = d->policy, .features = d->features, .lighting = &d->lighting,
        .object_to_world = world,
        .object_to_view = (d->features & PVR_CHUNK_RENDER_POLICY_ENVIRONMENT_MAP) ? &view : NULL,
        .begin_strip = pvr_chunk_material_binding_begin_strip,
        .begin_strip_data = &material
    };
    if(pvr_chunk_render_policy_binding_init(&binding, &config))
        return -1;

    pvr_vertex_t *vertices = d->workspace ? d->workspace : d->vertices;
    size_t n = d->workspace ? d->capacity : sizeof(d->vertices) / sizeof(d->vertices[0]);
    if(plan)
        return pvr_chunk_model_emit_clipped_prepared_filtered(
            plan, &frustum, d->clip, &sink, vertices, n,
            d->clipped, PVR_FRUSTUM_CLIP_MAX_VERTICES, select_strip,
            pvr_chunk_render_policy_binding_begin_strip, shade, &binding, NULL);
    return pvr_chunk_model_emit_clipped_filtered(
        model, &frustum, d->clip, &sink, vertices, n,
        d->clipped, PVR_FRUSTUM_CLIP_MAX_VERTICES, select_strip,
        pvr_chunk_render_policy_binding_begin_strip, shade, &binding, NULL);
}

int pvr_chunk_draw_model(pvr_chunk_drawer_t *d,
                         const pvr_chunk_model_view_t *model, const matrix_t *world) {
    return draw(d, model, NULL, world);
}

int pvr_chunk_draw_prepared(pvr_chunk_drawer_t *d,
                            const pvr_chunk_model_plan_t *plan, const matrix_t *world) {
    return draw(d, plan ? &plan->view : NULL, plan, world);
}

static int draw_node(size_t index, const pvr_chunk_hierarchy_node_t *node,
                     const matrix_t *world, void *data) {
    (void)index;
    return node->model ? pvr_chunk_draw_model(data, node->model, world) : 0;
}

int pvr_chunk_draw_object(pvr_chunk_drawer_t *d,
                          const pvr_chunk_hierarchy_t *object, const matrix_t *root,
                          matrix_t *worlds, size_t count) {
    if(!d) {
        errno = EINVAL;
        return -1;
    }
    return pvr_chunk_hierarchy_traverse(object, root, worlds, count, draw_node, d, NULL);
}

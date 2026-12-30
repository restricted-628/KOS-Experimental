/* KallistiOS ##version##
   Keep the previous bank drawable while streaming the next one. */
#include <kos.h>
#include <kos/fiber.h>
#include <dc/pvr_bank.h>
#include <dc/pvr_chunk_asset.h>
#include <lz4.h>
#include <inttypes.h>
#include <errno.h>
#include "assets.h"

KOS_INIT_FLAGS(INIT_DEFAULT);
#define CHECK(condition) do { if(!(condition)) { \
    printf("BANKS FAIL line=%d errno=%d\n", __LINE__, errno); \
    arch_panic("Bank test failed with resources retained"); \
} } while(0)

static const matrix_t identity __attribute__((aligned(32))) = {
    {1,0,0,0}, {0,1,0,0}, {0,0,1,0}, {0,0,0,1}
};
static pvr_texture_heap_t heap;
static pvr_texture_heap_slot_t slots[3];
static pvr_bank_layout_t layouts[4];
static pvr_bank_texture_t records[3];
static pvr_bank_t registry = {&heap, layouts, 4, records, 3};
static ovl_bank_group_t group;

/* Keep the first generation alive across a yield and a scene switch. */
_Alignas(32) static uint8_t borrower_stack[8192];
static void borrow(void *owner) {
    ovl_bank_token_t token = {0};
    ovl_bank_view_t old, resumed;
    CHECK(!ovl_bank_acquire(&group, &token));
    CHECK(!ovl_bank_get(&token, 11, &old));
    CHECK(!fiber_switch(owner));
    CHECK(token.bank != group.active);
    CHECK(!ovl_bank_get(&token, 11, &resumed) && resumed.data == old.data);
    CHECK(!ovl_bank_release(&token));
}

/* Hold the first scene across a second submission. Retire in reverse order. */
static void overlap(void) {
    ovl_bank_token_t token[2] = {0};
    pvr_bank_scene_t scene[2] = {0};
    pvr_bank_texture_t *pins[2][2];
    pvr_chunk_texture_binding_t bindings[2][2];
    const uint16_t ids[] = {7, 8};
    for(unsigned i = 0; i < 2; ++i) {
        CHECK(!ovl_bank_acquire(&group, &token[i]));
        CHECK(!pvr_bank_scene_begin(&scene[i], &registry, &token[i], ids, 2,
                                    pins[i], bindings[i]));
        CHECK(pins[i][0]->pinned == i + 1 && pins[i][1]->pinned == i + 1);
        pvr_render_ticket_t ticket;
        CHECK(!pvr_frame_submit(&(pvr_frame_draw_t){0}, &ticket));
        CHECK(!pvr_bank_scene_track(&scene[i], &ticket));
        CHECK(!pvr_bank_scene_track(&scene[i], &ticket));
    }
    CHECK(scene[0].ticket.id != scene[1].ticket.id && pins[0][0] == pins[1][0]);
    CHECK(pvr_bank_scene_track(&scene[0], &scene[1].ticket) < 0 && errno == EINVAL);
    pvr_bank_scene_t copy = scene[1];
    CHECK(pvr_bank_scene_retire(&copy) < 0 && errno == EINVAL);
    CHECK(!pvr_render_ticket_wait(&scene[1].ticket, PVR_RENDER_STAGE_COMPLETE, 2000));
    CHECK(!pvr_bank_scene_retire(&scene[1]) && !ovl_bank_release(&token[1]));
    CHECK(pins[0][0]->pinned == 1 && slots[pins[0][0]->handle.slot].pinned);
    CHECK(!pvr_bank_scene_retire(&scene[0]) && !ovl_bank_release(&token[0]));
    CHECK(!pins[0][0]->pinned && !slots[pins[0][0]->handle.slot].pinned);
}

static void draw(unsigned expected) {
    ovl_bank_token_t token = {0};
    ovl_bank_view_t recipe, bytes;
    pvr_bank_scene_t scene = {0};
    pvr_bank_texture_t *pins[2];
    pvr_chunk_texture_binding_t bindings[2];
    CHECK(!ovl_bank_acquire(&group, &token));
    CHECK(!ovl_bank_get(&token, 10, &recipe) && recipe.asset->bytes == 4);
    CHECK(!ovl_bank_get(&token, 11, &bytes));
    pvr_chunk_asset_view_t asset;
    pvr_chunk_model_view_t model;
    CHECK(!pvr_chunk_asset_open(bytes.data, bytes.asset->bytes, &asset));
    CHECK(!pvr_chunk_asset_load(&asset, NULL, NULL, NULL, 0, &model));
    CHECK(!pvr_bank_scene_begin(&scene, &registry, &token, recipe.data, 2, pins, bindings));
    pvr_poly_cxt_t context;
    pvr_poly_cxt_col(&context, PVR_LIST_OP_POLY);
    context.gen.culling = PVR_CULLING_NONE;
    pvr_chunk_material_binding_t material;
    CHECK(!pvr_chunk_material_binding_init(&material, &context, &scene.table,
                                          PVR_GEOMETRY_SINK_CURRENT_LIST));
    pvr_geometry_sink_t sink;
    CHECK(!pvr_geometry_sink_init_current(&sink));
    CHECK(!pvr_wait_ready());
    pvr_scene_begin();
    CHECK(!pvr_list_begin(PVR_LIST_OP_POLY));
    pvr_vertex_t vertices[8];
    pvr_chunk_render_result_t result;
    CHECK(!pvr_chunk_model_emit(&model, &identity, &sink, vertices, 8,
        pvr_chunk_material_binding_begin_strip, NULL, &material, &result));
    CHECK(result.emitted_strips == 2 && result.emitted_vertices == 8);
    pvr_render_ticket_t ticket;
    CHECK(!pvr_list_finish() && !pvr_scene_finish_tracked(&ticket));
    CHECK(!pvr_bank_scene_track(&scene, &ticket));
    CHECK(!pvr_render_ticket_wait(&ticket, PVR_RENDER_STAGE_COMPLETE, 2000));
    CHECK(!pvr_bank_scene_retire(&scene));
#ifdef BANK_CHECK_PIXELS
    if(expected) {
        CHECK(!pvr_render_ticket_wait(&ticket, PVR_RENDER_STAGE_DISPLAYED, 2000));
        vid_framebuffer_info_t fb;
        CHECK(!vid_get_framebuffer_info(VID_FRAMEBUFFER_DISPLAYED, &fb));
        CHECK(fb.pixel_mode == PM_RGB565 && fb.width == 640 && fb.height == 480);
        const volatile uint32_t *pixels = fb.address;
        unsigned left = pixels[(116 * fb.stride_bytes + 128 * 2) / 4] & 65535;
        unsigned right = pixels[(208 * fb.stride_bytes + 490 * 2) / 4] & 65535;
        /* Ignore low color bits to tolerate RGB565 dithering. */
        CHECK(!((left ^ expected) & 0xe71c) && !((right ^ 0xffe0) & 0xe71c));
    }
#else
    (void)expected;
#endif
    CHECK(!ovl_bank_release(&token));
}

static void drain(ovl_bank_t **bank) {
    uint64_t until = timer_ms_gettime64() + 10000;
    while(ovl_bank_retire(bank) < 0) {
        CHECK(errno == EAGAIN && timer_ms_gettime64() < until);
        thd_pass();
    }
}

static void check_palettes(void) {
    pvr_set_pal_format(PVR_PAL_ARGB8888);
    ovl_bank_options_t opts = {.ram_limit = 16384, .timeout_ms = 5000,
        .textures = pvr_bank_target(&registry), .decode = LZ4_decompress_safe};
    ovl_bank_t *test = NULL;
    CHECK(!ovl_bank_prepare(&test, "/cd/indexed.bin", &indexed, &opts));
    CHECK(!ovl_bank_activate(&group, test));
    ovl_bank_token_t token = {0};
    CHECK(!ovl_bank_acquire(&group, &token));
    pvr_bank_scene_t scene = {0};
    pvr_bank_texture_t *pins[2];
    pvr_chunk_texture_binding_t bindings[2];
    const uint16_t ids[] = {3, 4};
    CHECK(pvr_bank_scene_begin(&scene, &registry, &token, ids, 2, pins, bindings) < 0 &&
          errno == EBUSY && !scene.owner);
    CHECK(!pvr_bank_scene_begin(&scene, &registry, &token, ids, 1, pins, bindings));
    pvr_bank_scene_t other = {0};
    pvr_bank_texture_t *second[2];
    pvr_chunk_texture_binding_t extra[2];
    CHECK(pvr_bank_scene_begin(&other, &registry, &token, ids, 2, second, extra) < 0 &&
          errno == EBUSY && pins[0]->pinned == 1);
    CHECK(!pvr_bank_scene_begin(&other, &registry, &token, ids, 1, second, extra));
    CHECK(pins[0]->pinned == 2 && !pvr_bank_scene_discard(&other));
    CHECK(pins[0]->pinned == 1 && !pvr_bank_scene_discard(&scene));
    CHECK(!pvr_bank_scene_begin(&scene, &registry, &token, ids + 1, 1, pins, bindings));
    CHECK(!pvr_bank_scene_discard(&scene));
    CHECK(!ovl_bank_release(&token));
    CHECK(!ovl_bank_deactivate(&group));
    drain(&test);
}

static void run(bool staged) {
    ovl_bank_options_t opts = {.ram_limit = 32768, .timeout_ms = 5000,
        .textures = pvr_bank_target(&registry), .stage_textures = staged,
        .decode = LZ4_decompress_safe};
    ovl_bank_t *first = NULL, *test = NULL;
    CHECK(!ovl_bank_prepare(&first, "/cd/a.bin", &bank_a, &opts));
    CHECK(!ovl_bank_activate(&group, first));
    overlap();
    CHECK(!ovl_bank_prepare_async(&test, "/cd/b.bin", &bank_b, &opts));
    ovl_bank_t *overflow = NULL;
    CHECK(ovl_bank_prepare_async(&overflow, "/cd/b.bin", &bank_b, &opts) < 0 &&
          errno == ENOSPC && !overflow && group.active == first);
    CHECK(ovl_bank_poll(test) == 0 && !ovl_bank_cancel(test));
    drain(&test);
    CHECK(group.active == first);
    draw(0xf800);

    unsigned moves = 0, frames = 1;
    size_t direct = 0, copied = 0, sectors = 0, peak = 0, scratch = 0;
    uint64_t worst = 0, start = timer_us_gettime64();
    ovl_bank_stats_t previous;
    CHECK(!ovl_bank_get_stats(first, &previous));
    kfiber_t *borrower = fiber_create(borrower_stack, sizeof(borrower_stack), borrow,
                                       fiber_current());
    CHECK(borrower && !fiber_switch(borrower));
    uint64_t frame = timer_us_gettime64();
    for(unsigned i = 0; i < 100; ++i) {
        ovl_bank_t *old = group.active, *next = NULL;
        ovl_bank_token_t held = {0};
        CHECK(!ovl_bank_acquire(&group, &held));
        CHECK(!ovl_bank_prepare_async(&next, i & 1 ? "/cd/a.bin" : "/cd/b.bin",
                                      i & 1 ? &bank_a : &bank_b, &opts));
        int status;
        while((status = ovl_bank_poll(next)) == 0) {
            draw(0);
            ++frames;
            uint64_t now = timer_us_gettime64();
            if(now - frame > worst) worst = now - frame;
            frame = now;
        }
        CHECK(status == 1);
        ovl_bank_stats_t stats;
        CHECK(!ovl_bank_get_stats(next, &stats) && stats.shared == 1);
        size_t live = previous.ram_bytes - previous.scratch_bytes + stats.ram_bytes;
        if(live > peak) peak = live;
        if(stats.scratch_bytes > scratch) scratch = stats.scratch_bytes;
        previous = stats;
        direct += stats.direct_bytes;
        copied += stats.staged_bytes;
        sectors += stats.sectors;
        CHECK(!ovl_bank_activate(&group, next));
        CHECK(ovl_bank_retire(&old) < 0 && errno == EBUSY);
        CHECK(!ovl_bank_release(&held));
        if(!i) {
            CHECK(ovl_bank_retire(&old) < 0 && errno == EBUSY);
            CHECK(!fiber_switch(borrower) && !fiber_destroy(borrower));
        }
        drain(&old);
        int moved;
        while((moved = pvr_bank_compact_step(&registry)) == 1) ++moves;
        CHECK(!moved);
#ifdef BANK_CHECK_PIXELS
        draw(i & 1 ? 0xf800 : 0x07ff);
        ++frames;
#endif
    }
    draw(0xf800);
    ++frames;
    CHECK(moves && (staged ? copied : direct) == 100 * 8192);
    ovl_bank_t *last = group.active;
    CHECK(!ovl_bank_deactivate(&group));
    drain(&last);
    for(size_t i = 0; i < 3; ++i)
        CHECK(!records[i].references && !records[i].pinned);
    printf("BANKS mode=%s swaps=100 frames=%u moves=%u headers=%u ram=%zu scratch=%zu "
           "direct=%zu staged=%zu sectors=%zu worst_us=%" PRIu64
           " elapsed_us=%" PRIu64 "\n", staged ? "staged" : "direct", frames, moves,
           frames * 2, peak, scratch, direct, copied, sectors, worst,
           timer_us_gettime64() - start);
}

int main(void) {
    CHECK(fiber_attach());
    CHECK(!pvr_init_defaults());
    size_t cold = pvr_mem_available();
    layouts[0].id = 1;
    layouts[1].id = 2;
    CHECK(!pvr_txr_surface_init(&layouts[0].prototype, 64, 64, PVR_TXR_SURFACE_RGB565,
                                PVR_TXR_SURFACE_LINEAR, false));
    CHECK(!pvr_txr_surface_init_vq(&layouts[1].prototype, 128, 128,
                                   PVR_TXR_SURFACE_RGB565, 16, false));
    for(unsigned i = 2; i < 4; ++i) {
        layouts[i].id = i + 1;
        layouts[i].palette_id = i - 1;
        layouts[i].linear_source = i == 2;
        CHECK(!pvr_txr_surface_init(&layouts[i].prototype, 8, 8, PVR_TXR_SURFACE_PAL4BPP,
                                    PVR_TXR_SURFACE_TWIDDLED, false));
    }
    size_t vram = 2 * layouts[0].prototype.byte_size + layouts[1].prototype.byte_size;
    CHECK(!pvr_texture_heap_open(&heap, vram, slots, 3));
    /* Include one-time allocator setup in the empty-heap baseline. */
    CHECK(!pvr_texture_heap_close(&heap));
    size_t initial = pvr_mem_available();
    CHECK(!pvr_texture_heap_open(&heap, vram, slots, 3));
    check_palettes();
    run(false);
    run(true);
    CHECK(!pvr_texture_heap_close(&heap));
    printf("BANKS free_vram cold=%zu control=%zu final=%zu\n", cold, initial, pvr_mem_available());
    CHECK(pvr_mem_available() == initial);
    pvr_pipeline_status_t pipeline;
    CHECK(!pvr_get_pipeline_status(&pipeline) && !pipeline.faults.mask);
    CHECK(!pvr_shutdown());
    printf("BANKS RESULT failures=0 swaps=200 vram=%zu\n", vram);
    return 0;
}

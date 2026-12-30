/* KallistiOS ##version##
   Two cooperative services choose the next scene. The owner streams it
   from /cd and draws the current scene until its replacement is ready. */
#include <kos.h>
#include <kos/game_services.h>
#include <kos/game_disc.h>
#include <dc/fs_iso9660.h>
#include <dc/pvr_bank_frames.h>
#include <dc/pvr_chunk_asset.h>
#include <lz4.h>
#include <errno.h>
#include "assets.h"

KOS_INIT_FLAGS(INIT_DEFAULT);
#define CHECK(ok) do { if(!(ok)) { \
    printf("RESULT: FAIL line %d errno=%d\n", __LINE__, errno); \
    arch_panic("bank-frames"); \
} } while(0)

/* The separate cue file is a full sector of CPU data. Only the application
   fiber waits for it. The same drive worker also services both banks. */
static game_disc_task_t cues;
static uint8_t timing[2048] __attribute__((aligned(32)));
static uint32_t timing_fad;
static gdrom_direct_sector_type_t format;
static unsigned dwell;

static void read_cues(fiber_disc_t *disc, void *data) {
    (void)data;
    cdrom_request_status_t status;
    fiber_disc_read_t *read = fiber_disc_read_dma(disc, timing, timing_fad, 1, format, 5000);
    CHECK(read && !fiber_disc_await(read, &status));
    CHECK(status.state == CDROM_REQUEST_COMPLETE &&
          status.backend == CDROM_REQUEST_BACKEND_DIRECT);
    CHECK(!fiber_disc_read_destroy(read));
    CHECK(timing[0] == 4);
    dwell = timing[0];
}

static game_simulation_t simulation;
static game_stream_t stream;
static volatile unsigned requested;
static pvr_bank_frames_t *loop;
static unsigned frames, generation, load, ticks, shared;
static void *fixed_address;

/* One outstanding scene request. No driver calls or borrowed bank pointers
   on the carrier. The owner reads the one-word result under the IRQ lock. */
static void plan(fiber_service_t *self, fiber_service_message_t msg, void *data) {
    (void)self;
    (void)data;
    int irq = irq_disable();
    requested = msg.value;
    irq_restore(irq);
}

static void simulate(fiber_service_t *self, fiber_service_message_t msg, void *data) {
    (void)self;
    (void)data;
    if(msg.value == dwell)
        CHECK(!game_service_send(&stream.service, 0, msg.tag + 1));
}

static const matrix_t identity __attribute__((aligned(32))) = {
    {1,0,0,0}, {0,1,0,0}, {0,0,1,0}, {0,0,0,1}
};

static int draw(void *data, const ovl_bank_token_t *token,
                const pvr_chunk_texture_table_view_t *table) {
    (void)data;
    void *address = table->table.bindings[1].surface->vram;
    if(!fixed_address) fixed_address = address;
    CHECK(address == fixed_address);
    ovl_bank_view_t bytes;
    CHECK(!ovl_bank_get(token, 11, &bytes));
    pvr_chunk_asset_view_t asset;
    pvr_chunk_model_view_t model;
    CHECK(!pvr_chunk_asset_open(bytes.data, bytes.asset->bytes, &asset));
    CHECK(!pvr_chunk_asset_load(&asset, NULL, NULL, NULL, 0, &model));

    pvr_poly_cxt_t context;
    pvr_poly_cxt_col(&context, PVR_LIST_OP_POLY);
    context.gen.culling = PVR_CULLING_NONE;
    pvr_chunk_material_binding_t material;
    CHECK(!pvr_chunk_material_binding_init(&material, &context, table,
                                          PVR_GEOMETRY_SINK_CURRENT_LIST));
    pvr_geometry_sink_t sink;
    CHECK(!pvr_geometry_sink_init_current(&sink));
    pvr_vertex_t vertices[8];
    pvr_chunk_render_result_t result;
    CHECK(!pvr_chunk_model_emit(&model, &identity, &sink, vertices, 8,
        pvr_chunk_material_binding_begin_strip, NULL, &material, &result));
    CHECK(result.emitted_strips == 2 && result.emitted_vertices == 8);
    ++frames;
    return 0;
}

static int update(void *data, const ovl_bank_token_t *token, pvr_bank_frame_t *frame) {
    (void)data;
    if(generation != token->generation) {
        generation = token->generation;
        ovl_bank_stats_t stats;
        CHECK(!ovl_bank_get_stats(token->bank, &stats));
        if(generation > 1) {
            CHECK(stats.shared == 1 && stats.direct_bytes == 8192);
            ++shared;
        }
        ticks = 0;
    }
    if(cues.fiber) CHECK(game_disc_poll(&cues) >= 0);
    if(generation == 9 && ticks == dwell) return 0;
    if(dwell) {
        CHECK(++ticks < 300);
        if(ticks <= dwell && generation < 9)
            CHECK(!game_service_send(&simulation.service, generation, ticks));
    }
    int irq = irq_disable();
    unsigned next = requested;
    irq_restore(irq);
    if(next > load) {
        if(!pvr_bank_frames_load(loop, next & 1 ? "/cd/a.bin" : "/cd/b.bin",
                                  next & 1 ? &bank_a : &bank_b))
            load = next;
        else CHECK(errno == EBUSY);
    }
    ovl_bank_view_t recipe;
    CHECK(!ovl_bank_get(token, 10, &recipe));
    frame->ids = recipe.data;
    frame->count = 2;
    frame->opaque = draw;
    return 1;
}

static void close_loop(void) {
    while(pvr_bank_frames_close(&loop) < 0) {
        CHECK(errno == EAGAIN);
        thd_pass();
    }
}

int main(void) {
    pvr_bank_layout_t layouts[2] = {{.id = 1}, {.id = 2, .fixed = true}};
    CHECK(!pvr_txr_surface_init(&layouts[0].prototype, 64, 64, PVR_TXR_SURFACE_RGB565,
                                PVR_TXR_SURFACE_LINEAR, false));
    CHECK(!pvr_txr_surface_init_vq(&layouts[1].prototype, 128, 128,
                                   PVR_TXR_SURFACE_RGB565, 16, false));
    pvr_bank_frames_config_t config = {
        .layouts = layouts, .layout_count = 2, .textures = 3, .compact = true,
        .vram_bytes = 2 * layouts[0].prototype.byte_size + layouts[1].prototype.byte_size,
        .loading = {.ram_limit = 32768, .timeout_ms = 5000, .decode = LZ4_decompress_safe}
    };
    CHECK(fiber_attach());
    fiber_disc_t *disc = fiber_disc_create(1);
    iso9660_file_info_t info;
    gdrom_direct_probe_result_t probe;
    CHECK(disc && !fs_iso9660_get_path_info("/cd/timing.bin", &info));
    CHECK(info.size == sizeof(timing) && !gdrom_direct_probe(&probe, 4000));
    timing_fad = info.extent_fad;
    format = probe.status.disc_type == CD_CDROM_XA || probe.status.disc_type == CD_CDI
        ? GDROM_DIRECT_SECTOR_MODE2_FORM1 : GDROM_DIRECT_SECTOR_MODE1;
    CHECK(!game_disc_start(&cues, disc, read_cues, NULL));

    fiber_service_executor_t *executor = fiber_service_executor_create();
    CHECK(executor);
    CHECK(!game_service_add(executor, simulation, 8, simulate, NULL));
    CHECK(!game_service_add(executor, stream, 2, plan, NULL));
    CHECK(!fiber_service_executor_start(executor, NULL));

    CHECK(!pvr_bank_frames_open(&loop, &config));
    CHECK(!pvr_bank_frames_load(loop, "/cd/a.bin", &bank_a));
    load = 1;
    CHECK(!pvr_bank_frames_run(loop, update, NULL));
    CHECK(!fiber_service_executor_destroy(executor));
    CHECK(!cues.fiber && !fiber_disc_shutdown(disc) && !fiber_disc_destroy(disc));
    close_loop();
    CHECK(!loop && generation == 9 && shared == 8 && frames >= 36);
    printf("FRAMES PASS frames=%u swaps=%u fixed=%p\n", frames, shared, fixed_address);
    return 0;
}

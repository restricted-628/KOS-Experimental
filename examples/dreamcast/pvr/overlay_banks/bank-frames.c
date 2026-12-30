/* KallistiOS ##version##
   Two independent workers choose the next scene. The owner streams it
   from /cd and draws the current scene until its replacement is ready. */
#include <kos.h>
#include <kos/game_worker.h>
#include <kos/game_disc.h>
#include <dc/pvr_bank_frames.h>
#include <lz4.h>
#include <errno.h>
#include "assets.h"

KOS_INIT_FLAGS(INIT_DEFAULT);
#define CHECK(ok) do { if(!(ok)) { \
    printf("RESULT: FAIL line %d errno=%d\n", __LINE__, errno); \
    arch_panic("bank-frames"); \
} } while(0)

#include "panels.h"

static game_disc_task_t cues;
static game_worker_t *simulation, *stream;
static volatile unsigned requested;
static pvr_bank_frames_t *loop;
static unsigned frames, generation, load, ticks, shared;
static void *fixed_address;

/* One outstanding scene request. No driver calls or borrowed bank pointers
   on the workers. The owner reads the one-word result under the IRQ lock. */
static void plan(game_worker_t *self, game_worker_message_t msg, void *data) {
    (void)self;
    (void)data;
    int irq = irq_disable();
    requested = msg.value;
    irq_restore(irq);
}

static void simulate(game_worker_t *self, game_worker_message_t msg, void *data) {
    (void)self;
    (void)data;
    if(msg.value == dwell)
        CHECK(!game_worker_post(stream, 0, msg.tag + 1));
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
    emit_panels(token, table, &identity);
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
            CHECK(!game_worker_post(simulation, generation, ticks));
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
    CHECK(disc);
    locate_cues();
    CHECK(!game_disc_start(&cues, disc, read_cues, NULL));

    const game_worker_config_t planner = {.handle = plan, .depth = 2, .stack_bytes = 16384};
    const game_worker_config_t sim = {.handle = simulate, .depth = 8};
    stream = game_worker_create("[plan]", &planner);
    simulation = game_worker_create("[sim]", &sim);
    CHECK(stream && simulation);

    CHECK(!pvr_bank_frames_open(&loop, &config));
    CHECK(!pvr_bank_frames_load(loop, "/cd/a.bin", &bank_a));
    load = 1;
    CHECK(!pvr_bank_frames_run(loop, update, NULL));
    CHECK(!game_worker_destroy(&simulation));
    CHECK(!game_worker_destroy(&stream));
    CHECK(!cues.fiber && !fiber_disc_shutdown(disc) && !fiber_disc_destroy(disc));
    close_loop();
    CHECK(!loop && generation == 9 && shared == 8 && frames >= 36);
    printf("FRAMES PASS frames=%u swaps=%u fixed=%p\n", frames, shared, fixed_address);
    return 0;
}

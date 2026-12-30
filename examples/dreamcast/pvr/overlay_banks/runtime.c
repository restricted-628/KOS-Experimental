/* KallistiOS ##version##
   Separate workers simulate and prepare transforms. Two hardware passes
   draw the same models from one texture table and share one ticket. */
#include <kos.h>
#include <dc/pvr_game.h>
#include <kos/lz4_block_service.h>
#include <lz4.h>
#include <errno.h>
#include "assets.h"

KOS_INIT_FLAGS(INIT_DEFAULT);
#define CHECK(ok) do { if(!(ok)) { \
    printf("RESULT: FAIL line %d errno=%d\n", __LINE__, errno); \
    arch_panic("runtime"); \
} } while(0)

#include "panels.h"

typedef struct snapshot {
    uint64_t generation;
    unsigned tick;
} snapshot_t;

typedef struct prepared {
    matrix_t transform[2];
    uint64_t generation;
} prepared_t;

static unsigned frames, passes_drawn, snapshots, released, used;
static volatile unsigned requested;
static kthread_t *owner, *sim_thread, *prepare_thread, *codec_thread;

/* Register only the codecs on the shared executor. The cue stays in
   persistent storage until the compression and decode jobs both retire. */
static uint8_t stacks[2][8192] __attribute__((aligned(32)));
static uint8_t packed[LZ4_COMPRESSBOUND(sizeof(timing))];
static lz4_block_service_t *encoder, *decoder;
static lz4_block_job_t encode, decode;

static int codecs(fiber_service_executor_t *executor, void *data) {
    (void)data;
    encoder = lz4_block_service_add(executor, stacks[0], sizeof(stacks[0]),
                                    LZ4_BLOCK_ENCODE, 1, sizeof(timing), 0);
    if(!encoder) return -1;
    decoder = lz4_block_service_add(executor, stacks[1], sizeof(stacks[1]),
                                    LZ4_BLOCK_DECODE, 1, sizeof(timing), sizeof(timing));
    return decoder ? 0 : -1;
}

static int decoded(void *bytes, size_t size, void *scratch, size_t capacity, void *data) {
    (void)scratch;
    (void)capacity;
    (void)data;
    codec_thread = thd_get_current();
    CHECK(codec_thread->flags & THD_SERVICE_EXECUTOR);
    return size == sizeof(timing) && !memcmp(bytes, timing, size) ? 0 : EILSEQ;
}

static void process_cue(pvr_game_t *game) {
    static bool encoding, decoding, done;
    if(!dwell || done) return;
    if(!encoding) {
        encode = (lz4_block_job_t){.source = timing, .source_bytes = sizeof(timing),
            .destination = packed, .destination_bytes = sizeof(packed)};
        CHECK(!lz4_block_submit(encoder, &encode));
        encoding = true;
    }
    if(!decoding) {
        int rc = lz4_block_poll(&encode, &decode.source_bytes);
        CHECK(rc >= 0);
        if(!rc) return;
        decode.source = packed;
        decode.destination_bytes = sizeof(timing);
        decode.consume = decoded;
        CHECK(!lz4_block_submit(decoder, &decode));
        decoding = true;
    }
    int rc = lz4_block_poll(&decode, NULL);
    CHECK(rc >= 0);
    if(rc && frames >= dwell) {
        CHECK(!pvr_game_post(game, PVR_GAME_SIMULATION, 0, 2));
        done = true;
    }
}

static void simulate(game_worker_t *self, game_worker_message_t msg, void *data) {
    (void)self;
    (void)data;
    CHECK(fiber_current() != fiber_main());
    CHECK(!(thd_get_current()->flags & THD_SERVICE_EXECUTOR));
    sim_thread = thd_get_current();
    irq_disable_scoped();
    requested = msg.value;
}

static int snapshot(void *data, const ovl_bank_token_t *token, void *input) {
    (void)data;
    *(snapshot_t *)input = (snapshot_t){token->generation, frames};
    ++snapshots;
    return 1;
}

static int prepare(game_worker_t *self, const void *input, void *output) {
    (void)self;
    const snapshot_t *s = input;
    prepared_t *p = output;
    CHECK(fiber_current() != fiber_main());
    CHECK(!(thd_get_current()->flags & THD_SERVICE_EXECUTOR));
    prepare_thread = thd_get_current();
    p->generation = s->generation;
    for(unsigned i = 0; i < 2; ++i) {
        matrix_t transform = {
            {1,0,0,0}, {0,0.5f,0,0}, {0,0,1,0},
            {(float)(s->tick % 16), i * 240.0f, 0, 1}
        };
        memcpy(&p->transform[i], &transform, sizeof(transform));
    }
    return 0;
}

static void release(void *data, void *input) {
    (void)data;
    (void)input;
    CHECK(thd_get_current() == owner);
    ++released;
}

static int draw(void *data, const ovl_bank_token_t *token,
                const pvr_chunk_texture_table_view_t *table, size_t pass, pvr_list_t list) {
    const prepared_t *p = data;
    CHECK(thd_get_current() == owner && list == PVR_LIST_OP_POLY);
    CHECK(pass == passes_drawn++ % 2);
    if(!p) return 0;
    CHECK(p->generation == token->generation);
    ++used;
    emit_panels(token, table, &p->transform[pass]);
    return 0;
}

static int update(pvr_game_t *game, void *data, const ovl_bank_token_t *token,
                  const void *prepared, pvr_bank_frame_t *frame) {
    (void)data;
    static unsigned tick;
    static bool loading;
    process_cue(game);
    ++tick;
    CHECK(frames < 300);
    unsigned next;
    {
        irq_disable_scoped();
        next = requested;
    }
    if(next == 2 && tick >= 12 && !loading) {
        CHECK(!pvr_game_load(game, "/cd/b.bin", &bank_b));
        loading = true;
    }
    if(token->generation == 2 && prepared && tick >= 30) return 0;
    ovl_bank_view_t recipe;
    CHECK(!ovl_bank_get(token, 10, &recipe));
    frame->ids = recipe.data;
    frame->count = 2;
    frame->masks[0] = frame->masks[1] = 1u << PVR_LIST_OP_POLY;
    frame->draw_pass = draw;
    frame->data = (void *)prepared;
    ++frames;
    return 1;
}

int main(void) {
    pvr_bank_layout_t layouts[2] = {{.id = 1}, {.id = 2, .fixed = true}};
    CHECK(!pvr_txr_surface_init(&layouts[0].prototype, 64, 64, PVR_TXR_SURFACE_RGB565,
                                PVR_TXR_SURFACE_LINEAR, false));
    CHECK(!pvr_txr_surface_init_vq(&layouts[1].prototype, 128, 128,
                                   PVR_TXR_SURFACE_RGB565, 16, false));
    const pvr_init_params_t params = {
        .vertex_buf_size = 512 * 1024, .opb_overflow_count = 1
    };
    const pvr_pass_config_t passes[] = {
        {.opb_sizes = {PVR_BINSIZE_16}}, {.opb_sizes = {PVR_BINSIZE_16}}
    };
    const pvr_bank_multipass_t mp = {.params = &params, .passes = passes, .count = 2};
    pvr_game_config_t config = {
        .frames = {
            .layouts = layouts, .layout_count = 2, .textures = 3, .compact = true,
            .vram_bytes = 2 * layouts[0].prototype.byte_size + layouts[1].prototype.byte_size,
            .multipass = &mp,
            .loading = {.ram_limit = 32768, .timeout_ms = 5000, .decode = LZ4_decompress_safe}
        },
        .disc_entry = read_cues,
        .register_jobs = codecs,
        .services[PVR_GAME_SIMULATION] = {.handle = simulate},
        .prepare = {.input_bytes = sizeof(snapshot_t), .output_bytes = sizeof(prepared_t),
                    .snapshot = snapshot, .work = prepare, .release = release}
    };
    owner = thd_get_current();
    locate_cues();
    pvr_game_t *game = NULL;
    CHECK(!pvr_game_open(&game, &config));
    CHECK(!pvr_game_load(game, "/cd/a.bin", &bank_a));
    /* A game can also pump during a loading screen without drawing. */
    CHECK(pvr_game_pump(game) >= 0);
    CHECK(!pvr_game_run(game, update));
    CHECK(sim_thread && prepare_thread && codec_thread);
    CHECK(sim_thread != owner && prepare_thread != owner && sim_thread != prepare_thread);
    CHECK(codec_thread != owner && codec_thread != sim_thread && codec_thread != prepare_thread);
    while(pvr_game_close(&game) < 0) {
        CHECK(errno == EAGAIN);
        thd_pass();
    }
    CHECK(!lz4_block_service_destroy(encoder));
    CHECK(!lz4_block_service_destroy(decoder));
    CHECK(passes_drawn == 2 * frames && used && released == snapshots);
    printf("RUNTIME PASS workers=2 codecs=LZ4 frames=%u passes=%u prepared=%u released=%u\n",
           frames, passes_drawn, used, released);
    return 0;
}

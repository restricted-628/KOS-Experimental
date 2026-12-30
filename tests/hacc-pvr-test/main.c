/* KallistiOS ##version##
   Dreamcast integration test for the PVRX provider in libPVR. */
#include <hacc/hacc.h>
#include <hacc/effects/post/ps2_post_chain.h>
#include <hacc/effects/volume/canopy_shafts.h>
#include <hacc/effects/volume/cloud_horizon.h>
#include <hacc/effects/volume/searchlight_cone.h>
#include <dc/mmu.h>
#include <errno.h>

#ifdef TEST_MMU
KOS_INIT_FLAGS(INIT_DEFAULT | INIT_MMU);
#else
KOS_INIT_FLAGS(INIT_DEFAULT);
#endif

#define CHECK(x) do { if(!(x)) { \
    printf("FAIL line %d, %s, errno %d\n", __LINE__, #x, errno); return 1; \
} } while(0)

static hacc_asm_prog_t effect;
static unsigned begins, finishes;
static void on_begin(void) { ++begins; }
static void on_finish(void) { ++finishes; }
static _Alignas(32) uint32_t src[32], dst[32];

int main(void) {
    sh4der_tilecut_t cut;
    hacc_rtt_pass_t pass;
    pvr_pipeline_status_t status;
    uint32_t cpu = 1, gpu = 1;
    const size_t bytes = 128 * (64 + HACC_PVR021_GUARD_ROWS) * 2;

    CHECK(mmu_enabled() == !!(__kos_init_flags & INIT_MMU));
    CHECK(!sh4der_pvrx_wait_hook(1));
    CHECK(hacc_asm("mov.r0 %r0, %1; mov.r1 %r1, %2; mul.r0.r1 %0, %r0, %r1;",
                   &effect, HACC_ASM_IN_C(0xffccaa88), HACC_ASM_IN_C(0xff80ffff)));
    CHECK(!pvr_init_defaults());
    CHECK(sh4der_pvrx_wait_hook(1));
    sh4der_pvrx_ta_errors_hook(1);
    sh4der_pvrx_scene_watch(on_begin, on_finish);
    sh4der_tilecut_init(&cut, 20, 15);
    CHECK(sh4der_tilecut_find(&cut));
    pvr_ptr_t target = pvr_mem_malloc(bytes);
    CHECK(target && !sh4der_pvrx_txr_clear(target, bytes));

    /* Exercise the effect headers with KOS contexts and caller-owned VRAM. */
    hacc_ps2_post_plan_t post;
    const uint32_t requested = HACC_PS2_POST_FLAG_BLOOM | HACC_PS2_POST_FLAG_DOF;
    hacc_ps2_post_plan(requested, 0, 0, &post);
    CHECK(post.active_flags == HACC_PS2_POST_FLAG_BLOOM);
    CHECK(post.bloom_front_buffer && !post.vram_bytes && !post.sync_waits_midframe);
    hacc_ps2_post_plan(requested, 16384, 0, &post);
    CHECK(post.active_flags == requested && post.vram_bytes == 16384);
    CHECK(post.bloom_front_buffer && !post.sync_waits_midframe);
    hacc_searchlight_cfg_t beam = {
        .origin = shz_vec3_init(0, 4, 0), .pitch_rad = -0.75f,
        .half_angle_rad = 0.2f, .range_m = 12
    };
    hacc_searchlight_frame_t frame;
    hacc_searchlight_eval(&beam, 0, 0, &frame);
    CHECK(frame.hits_ground && frame.ground_radius_x > 0);
    pvr_poly_cxt_t context;
    hacc_cloud_horizon_build_cxt(&context, target, 128, 64, PVR_TXRFMT_RGB565);
    CHECK(context.blend.dst == PVR_BLEND_INVSRCALPHA);
    hacc_canopy_shaft_build_cxt(&context, target, 128, 64, PVR_TXRFMT_RGB565);
    CHECK(context.blend.dst == PVR_BLEND_ONE && context.depth.write == PVR_DEPTHWRITE_DISABLE);

    CHECK(!hacc_rtt_begin(&cut, &pass, NULL, 96, 64, 128, 4, 2));
    CHECK(!hacc_rtt_begin(&cut, &pass, target, 96, 64, 80, 4, 2));
    CHECK(!hacc_rtt_begin(&cut, &pass, target, 96, 64, 128, 1, 2));
    CHECK(hacc_rtt_end(&cut, &pass, &cpu, &gpu) && !cpu && !gpu);
    CHECK(!pvr_get_pipeline_status(&status) && !status.scene_active);

    const uint32_t config = PVR_GET(PVR_FB_CFG_2);
    for(unsigned i = 0; i < 6; ++i) {
        CHECK(hacc_rtt_begin(&cut, &pass, target, 96, 64, 128, 4, 2));
        CHECK(!hacc_rtt_begin(&cut, &pass, target, 96, 64, 128, 4, 2));
        CHECK(sh4der_pvrx_wait_idle() == SH4DER_PVRX_WAIT_MISUSE);
        hacc_asm_emit_quad(effect.insn, effect.count, 96, 64);
        CHECK(hacc_rtt_end(&cut, &pass, &cpu, &gpu));
        CHECK(PVR_GET(PVR_FB_CFG_2) == config);
        CHECK(pass.ticket.target == target && pass.ticket.stride == 128);
        CHECK(!pvr_get_pipeline_status(&status) && pass.ticket.id == status.completed_render_id);
        hacc_asm_exec_quad(effect.insn, effect.count, 640, 480);
        CHECK(!sh4der_pvrx_wait_ready_poll(100000));
    }
    CHECK(sh4der_pvrx_wait_misuse() == 6 && !sh4der_pvrx_wait_timeouts());
    CHECK(begins == 12 && finishes == 12);

    sh4der_pvrx_scene_begin();
    CHECK(!pvr_list_begin(PVR_LIST_OP_POLY));
    pvr_poly_hdr_t hdr;
    sh4der_pvrx_clear_hdr(&hdr, PVR_LIST_OP_POLY);
    CHECK(!sh4der_pvrx_clip_set(&hdr, 0, 0, 20, 14));
    CHECK(sh4der_pvrx_clip_set(&hdr, 0, 0, 19, 14));
    CHECK(sh4der_pvrx_clear(&hdr, 0, 0, 640, 480, 0xff22ffff));
    CHECK(!pvr_list_finish());
    CHECK(!sh4der_pvrx_scene_finish() && !sh4der_pvrx_wait_idle());
    pvr_scene_begin();
    CHECK(sh4der_pvrx_wait_ready_poll(0) == SH4DER_PVRX_WAIT_MISUSE);
    CHECK(!pvr_scene_finish() && !sh4der_pvrx_wait_idle());
    CHECK(!pvr_get_pipeline_status(&status) && !status.faults.mask);

    sh4der_pvrx_dma_claim(1);
    CHECK(sh4der_pvrx_txr_upload(target, src, sizeof(src)) < 0);
    sh4der_pvrx_dma_claim(0);
    for(unsigned i = 0; i < 32; ++i)
        src[i] = i * 8765 + 1;
    CHECK(!sh4der_pvrx_txr_upload(target, src, sizeof(src)));
    CHECK(!sh4der_pvrx_vram_download(dst, target, sizeof(dst), SH4DER_PVRX_AREA_64,
                                     SH4DER_PVRX_END_POLL, SH4DER_PVRX_DMA_US));
    CHECK(!memcmp(src, dst, sizeof(src)));

    /* Read the even bank within the same allocation. Skip the first pair
       of cache lines if needed to keep the bank address aligned. */
    uintptr_t offset = ((uintptr_t)target - PVR_RAM_INT_BASE + 63u) & ~63u;
    pvr_ptr_t bank = (pvr_ptr_t)(PVR_RAM_BASE + offset / 2u);
    memset(dst, 0, sizeof(dst));
    CHECK(!sh4der_pvrx_vram_upload_start(bank, src, sizeof(src), SH4DER_PVRX_AREA_32));
    CHECK(sh4der_pvrx_vram_download_start(dst, bank, sizeof(dst), SH4DER_PVRX_AREA_32) < 0);
    uint64_t start = timer_us_gettime64();
    while(sh4der_pvrx_vram_upload_busy())
        CHECK(timer_us_gettime64() - start < SH4DER_PVRX_DMA_US);
    sh4der_pvrx_vram_upload_end();
    CHECK(!sh4der_pvrx_vram_download(dst, bank, sizeof(dst), SH4DER_PVRX_AREA_32,
                                     SH4DER_PVRX_END_IRQ, SH4DER_PVRX_DMA_US));
    CHECK(!memcmp(src, dst, sizeof(src)));
    sh4der_pvrx_scene_watch(NULL, NULL);
    sh4der_pvrx_ta_errors_hook(0);
    CHECK(!sh4der_pvrx_wait_hook(0));
    pvr_mem_free(target);
    CHECK(!pvr_shutdown());
    printf("RESULT: PASS (HACC, tickets, clip, DMA, MMU=%d)\n", (int)mmu_enabled());
    return 0;
}

/* One overlay, one offscreen pass, then a moving strip over its texture. */
#include <hacc/hacc.h>
#include <sh4der_kos_overlay.h>
#include <kos/sh4zam.h>
#include "dco_project.h"
#include "images.h"

KOS_INIT_FLAGS(INIT_DEFAULT);

static _Alignas(32) sh4der_kos_overlay_t headers;
static _Alignas(32) sh4der_kos_screen_packet_t panel, marker;

static int palette(uint32_t *colors) {
    const ovl_expected_t *member = &dco_project_members[DCO_MEMBER_PALETTE].expected;
    ovl_slot_t *slot;
    ovl_load_result_t load;
    int count;
    if(ovl_slot_create(&dco_project_slots[DCO_SLOT_GAME], &slot))
        return -1;
    int rc = ovl_load_memory(slot, ovl_image_palette, sizeof(ovl_image_palette),
                             member, &load);
    if(!rc) {
        rc = ovl_call(slot, member, colors, &count) || count != 3;
        if(ovl_unload(slot))
            return -1;
    }
    return ovl_slot_destroy(slot) || rc;
}

static int paint(pvr_ptr_t target, const uint32_t *colors) {
    sh4der_tilecut_t cut;
    hacc_rtt_pass_t pass;
    const hacc_asm_insn_t program[] = {
        HACC_ASM_COL(HACC_ASM_MOV_R0, colors[0]),
        HACC_ASM_COL(HACC_ASM_MUL_R0, colors[1])
    };
    sh4der_tilecut_init(&cut, 20, 15);
    if(!sh4der_tilecut_find(&cut) ||
       !hacc_rtt_begin(&cut, &pass, target, 128, 64, 128, 4, 2))
        return -1;
    hacc_asm_emit_quad(program, 2, 128, 64);
    return hacc_rtt_end(&cut, &pass, NULL, NULL) ? 0 : -1;
}

static int opaque(void *unused) {
    (void)unused;
    return pvr_prim(&panel, sizeof(panel));
}

static int translucent(void *unused) {
    (void)unused;
    return pvr_prim(&marker, sizeof(marker));
}

static int display(pvr_ptr_t target, uint32_t color) {
    pvr_poly_cxt_t context;
    pvr_render_ticket_t ticket;
    const pvr_frame_draw_t frame = {.opaque = opaque, .translucent = translucent};

    pvr_poly_cxt_txr(&context, PVR_LIST_OP_POLY,
                     PVR_TXRFMT_RGB565 | PVR_TXRFMT_NONTWIDDLED,
                     128, 64, target, PVR_FILTER_NONE);
    context.gen.culling = PVR_CULLING_NONE;
    pvr_poly_compile(&panel.header, &context);
    for(unsigned i = 0; i < 4; ++i) {
        float u = i & 1, v = i >> 1;
        panel.vertices[i] = (pvr_vertex_t){
            .flags = i == 3 ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX,
            .x = 64 + 512 * u, .y = 112 + 256 * v, .z = 1,
            .u = u, .v = v, .argb = 0xffffffff
        };
    }
    if(sh4der_kos_overlay_prepare(&headers))
        return -1;
    for(unsigned i = 0; i < 128; ++i) {
        const float rect[] = {312 + 232 * shz_sin_u16(i * 512), 128, 16, 224};
        if(sh4der_kos_overlay_quad(&headers, SH4DER_KOS_OVERLAY_ALPHA,
                                   rect, 2, color, &marker) ||
           pvr_frame_submit(&frame, &ticket))
            return -1;
    }
    return pvr_render_ticket_wait(&ticket, PVR_RENDER_STAGE_DISPLAYED, 2000);
}

int main(void) {
    uint32_t colors[3];
    if(palette(colors) || pvr_init_defaults())
        return 1;

    /* The resident owns the texture until the last sampling frame retires. */
    pvr_ptr_t target = pvr_mem_malloc(128 * (64 + HACC_PVR021_GUARD_ROWS) * 2);
    int rc = !target || !sh4der_pvrx_wait_hook(1) || paint(target, colors) ||
             display(target, colors[2]);
    sh4der_pvrx_wait_hook(0);
    if(!rc)
        pvr_mem_free(target);
    if(pvr_shutdown())
        rc = 1;
    printf("RESULT: %s (graphics stack)\n", rc ? "FAIL" : "PASS");
    return rc;
}

/* KallistiOS ##version##
   Common disc cue and Chunk model for the two frame loop examples. */
#ifndef EXAMPLE_PANELS_H
#define EXAMPLE_PANELS_H
#include <dc/fs_iso9660.h>
#include <dc/pvr_chunk_asset.h>

/* The separate cue file is a full sector of CPU data. Only the application
   fiber waits for it. The same drive worker also services both banks. */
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

static void locate_cues(void) {
    iso9660_file_info_t info;
    gdrom_direct_probe_result_t probe;
    CHECK(!fs_iso9660_get_path_info("/cd/timing.bin", &info));
    CHECK(info.size == sizeof(timing) && !gdrom_direct_probe(&probe, 4000));
    timing_fad = info.extent_fad;
    format = probe.status.disc_type == CD_CDROM_XA || probe.status.disc_type == CD_CDI
        ? GDROM_DIRECT_SECTOR_MODE2_FORM1 : GDROM_DIRECT_SECTOR_MODE1;
}

static void emit_panels(const ovl_bank_token_t *token,
                        const pvr_chunk_texture_table_view_t *table,
                        const matrix_t *transform) {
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
    CHECK(!pvr_chunk_model_emit(&model, transform, &sink, vertices, 8,
        pvr_chunk_material_binding_begin_strip, NULL, &material, &result));
    CHECK(result.emitted_strips == 2 && result.emitted_vertices == 8);
}
#endif

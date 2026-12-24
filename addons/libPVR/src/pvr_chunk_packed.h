/* KallistiOS ##version##
   Materialize an immutable stream pair using its converter-generated statistics. */
#ifndef PVR_CHUNK_PACKED_H
#define PVR_CHUNK_PACKED_H

#include "pvr_asset_internal.h"
#include <dc/pvr_chunk_model_table.h>
#include <errno.h>
#include <string.h>

int pvr_chunk_asset_load_selected(
    const pvr_chunk_model_table_view_t *selected,
    const pvr_chunk_model_info_t *info,
    const pvr_chunk_asset_view_t *view, size_t vertex_ordinal,
    size_t polygon_ordinal,
    pvr_chunk_asset_decoder_t decoder, void *decoder_data,
    void *workspace, size_t workspace_bytes,
    pvr_chunk_model_view_t *model_view);

static inline int chunk_open_packed(const pvr_chunk_model_t *model,
                                    const pvr_chunk_model_info_t *info,
                                    pvr_chunk_model_view_t *out) {
    if(KOS_ASSET_CHECKS) {
        pvr_chunk_model_info_t actual;
        if(pvr_chunk_model_validate(model, &actual) < 0)
            return -1;
        /* Compare native counters only after decoding the little-endian record. */
        _Static_assert(sizeof(actual) == 12 * sizeof(size_t) + 2 * sizeof(uint32_t),
                       "unexpected model info padding");
        if(memcmp(&actual, info, sizeof(actual))) {
            errno = actual.requirements ? ENOTSUP : EILSEQ;
            return -1;
        }
    }
    out->model = *model;
    out->info = *info;
    return 0;
}

#endif

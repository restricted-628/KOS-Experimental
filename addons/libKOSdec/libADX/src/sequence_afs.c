/* Copyright (C) 2026 Joseph Black */
#include <kosdec/adx_partition.h>
#include <kosdec/adx_sequence.h>

enum kosdec_adx_status kosdec_adx_sequence_enqueue_afs(
    struct kosdec_adx_sequence *s, const struct kosdec_adx_partition_registry *registry,
    unsigned id, uint32_t file, struct kosdec_adx_view *storage, uint32_t tag) {
    if(!s || !storage) return KOSDEC_ADX_BAD_ARGUMENT;
    struct kosdec_adx_view view;
    enum kosdec_adx_partition_status status =
        kosdec_adx_partition_resolve_view(registry, id, file, &view);
    if(status == KOSDEC_ADX_PARTITION_NOT_FOUND) return KOSDEC_ADX_NOT_FOUND;
    if(status != KOSDEC_ADX_PARTITION_OK) return KOSDEC_ADX_BAD_ARGUMENT;
    if(!view.bytes) return KOSDEC_ADX_UNSUPPORTED;

    /* Enqueue only copies the descriptor. Commit the view on success so
       a full queue or terminal leaves caller storage untouched. */
    struct kosdec_adx_source source = {kosdec_adx_view_read_at, storage, view.bytes, tag};
    enum kosdec_adx_status result = kosdec_adx_sequence_enqueue(s, &source);
    if(result == KOSDEC_ADX_MORE) *storage = view;
    return result;
}

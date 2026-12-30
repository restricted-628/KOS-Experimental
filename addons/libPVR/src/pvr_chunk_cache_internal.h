/* KallistiOS ##version##
   The host checks all immutable records. On SH-4, check the descriptor
   once per ordinary draw and bound each strip as it is consumed. */
#ifndef PVR_CHUNK_CACHE_INTERNAL_H
#define PVR_CHUNK_CACHE_INTERNAL_H

#include <dc/pvr_chunk_cache.h>
#include <kos/asset_checks.h>
#include <errno.h>

int pvr_chunk_cache_layout_valid(const pvr_chunk_model_cache_t *cache);
int pvr_chunk_two_volume_cache_layout_valid(
    const pvr_chunk_two_volume_cache_t *cache);

static inline int chunk_cache_check(const pvr_chunk_model_cache_t *cache) {
    return KOS_ASSET_CHECKS ? pvr_chunk_model_cache_validate(cache) :
                              pvr_chunk_cache_layout_valid(cache);
}

static inline int chunk_two_volume_cache_check(
    const pvr_chunk_two_volume_cache_t *cache) {
    return KOS_ASSET_CHECKS ? pvr_chunk_model_two_volume_cache_validate(cache) :
                              pvr_chunk_two_volume_cache_layout_valid(cache);
}

static inline int chunk_strip_bounds(const pvr_chunk_cached_strip_t *strip,
                                     size_t count, size_t maximum) {
    if(strip->vertex_count < 3u || strip->vertex_count > maximum ||
       strip->first_vertex > count || strip->vertex_count > count - strip->first_vertex) {
        errno = EILSEQ;
        return -1;
    }
    return 0;
}

#endif

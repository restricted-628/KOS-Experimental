/* KallistiOS ##version## */
#ifndef KOS_LZ4_SEEK_INTERNAL_H
#define KOS_LZ4_SEEK_INTERNAL_H

#include <kos/lz4_seek.h>
#include <kos/asset_checks.h>
#include "lz4_seek_format.h"
#include <errno.h>

struct lz4_seek {
    lz4_seek_reader_t read_at;
    void *context;
    uint32_t size, block, span;
    int checked;
    uint8_t index[];
};

static inline int kls_fail(int error) {
    errno = error;
    return -1;
}

/* A synthetic entry before the wire index holds the first payload offset. */
static inline uint32_t kls_offset(const lz4_seek_t *f, uint32_t i) {
    return kls_get(f->index + KLS_ENTRY * i);
}

static inline size_t kls_bytes(const lz4_seek_t *f, uint32_t i) {
    uint32_t left = f->size - i * f->block;
    return left < f->block ? left : f->block;
}

/* The checked open already bounded every entry. Packaged readers only
   need the selected block to fit the actual extent and decode workspace. */
static inline int kls_range(const lz4_seek_t *f, uint32_t i) {
    uint32_t start = kls_offset(f, i), end = kls_offset(f, i + 1);
    return start >= kls_offset(f, 0) && end > start && end <= f->span &&
           end - start <= kls_bytes(f, i);
}

static inline int kls_valid(const lz4_seek_t *f, uint32_t offset,
                            const void *dst, size_t bytes) {
    return f && offset <= f->size && bytes <= f->size - offset && (dst || !bytes);
}

int kls_verify(const lz4_seek_t *f, uint32_t i, const void *decoded);
#endif

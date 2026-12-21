/* Internal helpers for resident, independent, dictionary-free frames. */
#ifndef KOS_LZ4_FRAME_INTERNAL_H
#define KOS_LZ4_FRAME_INTERNAL_H
#include <stdint.h>
#include <lz4frame.h>

int kos_lz4_decode_blocks(const uint8_t *src, size_t left, uint8_t *out,
                          size_t bytes, size_t block_bytes, const LZ4F_frameInfo_t *info);

/* Borrowed buffers must be disjoint even on the error paths. */
static inline int ranges_overlap(const void *left, size_t left_size,
                                 const void *right, size_t right_size) {
    uintptr_t left_start = (uintptr_t)left;
    uintptr_t right_start = (uintptr_t)right;

    if(left_start > UINTPTR_MAX - left_size ||
       right_start > UINTPTR_MAX - right_size)
        return -1;
    return left_start < right_start + right_size &&
           right_start < left_start + left_size;
}

#endif

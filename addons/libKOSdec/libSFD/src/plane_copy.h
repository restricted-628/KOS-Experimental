/* Copyright (C) 2026 Joseph Black */
#ifndef KOSDEC_SFD_PLANE_COPY_H
#define KOSDEC_SFD_PLANE_COPY_H

#include <stdint.h>
#include <string.h>
#ifdef __sh__
#include <sh4zam/shz_mem.h>
#endif

/* Copy disjoint borrowed picture data to a retained main-RAM slot.
   Neither the public frame nor the supplied workspace promises cache-line
   alignment. Keep the ordinary caller's alignment and FPU-mode contract. */
static inline void sfd_copy_plane(uint8_t *dst, const uint8_t *src, size_t bytes) {
#ifdef __sh__
    if(!(((uintptr_t)dst | (uintptr_t)src | bytes) & 7u) &&
       !(__builtin_sh_get_fpscr() & ((1u << 19) | (1u << 20)))) {
        if(!(((uintptr_t)dst | bytes) & 31u))
            shz_memcpy32(dst, src, bytes);
        else
            shz_memcpy8(dst, src, bytes);
        return;
    }
#endif
    memcpy(dst, src, bytes);
}

/* Every plane in a queue slot starts on a cache line. Every 8x8 tile
   starts on an eight-byte boundary, including the chroma tiles. */
static inline uint8_t *sfd_pack_yuv_tile(uint8_t *dst, const uint8_t *src, size_t stride) {
#ifdef __sh__
    /* Each aligned 8-byte row fits in one double-width move. Start at
       the last row so pre-decrement stores produce increasing row order.
       Restore normal transfer width before returning to C. */
    const uint8_t *in = src + 7 * stride;
    uint8_t *out = dst + 64;
    __asm__ volatile(
        "fschg\n\t"
        "fmov.d @%[in],dr0\n\t" "sub %[stride],%[in]\n\t"
        "fmov.d @%[in],dr2\n\t" "sub %[stride],%[in]\n\t"
        "fmov.d dr0,@-%[out]\n\t"
        "fmov.d dr2,@-%[out]\n\t"
        "fmov.d @%[in],dr0\n\t" "sub %[stride],%[in]\n\t"
        "fmov.d @%[in],dr2\n\t" "sub %[stride],%[in]\n\t"
        "fmov.d dr0,@-%[out]\n\t"
        "fmov.d dr2,@-%[out]\n\t"
        "fmov.d @%[in],dr0\n\t" "sub %[stride],%[in]\n\t"
        "fmov.d @%[in],dr2\n\t" "sub %[stride],%[in]\n\t"
        "fmov.d dr0,@-%[out]\n\t"
        "fmov.d dr2,@-%[out]\n\t"
        "fmov.d @%[in],dr0\n\t" "sub %[stride],%[in]\n\t"
        "fmov.d @%[in],dr2\n\t"
        "fmov.d dr0,@-%[out]\n\t"
        "fmov.d dr2,@-%[out]\n\t"
        "fschg"
        : [in] "+&r"(in), [out] "+&r"(out)
        : [stride] "r"(stride)
        : "fr0", "fr1", "fr2", "fr3", "memory");
#else
    for(unsigned row = 0; row < 8; ++row) {
        memcpy(__builtin_assume_aligned(dst + row * 8, 8),
               __builtin_assume_aligned(src + row * stride, 8), 8);
    }
#endif
    return dst + 64;
}

#endif

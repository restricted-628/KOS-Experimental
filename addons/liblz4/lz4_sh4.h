/* KallistiOS ##version##

   addons/liblz4/lz4_sh4.h
   Dreamcast memory hooks for the pinned Block and HC codecs.
*/

#ifndef KOS_LZ4_SH4_H
#define KOS_LZ4_SH4_H

#include <sh4zam/shz_mem.h>

/* The forced include above brings in assert.h. Leave assertion policy to
   lz4.c, which otherwise inherits active assertions even at LZ4_DEBUG=0. */
#if !defined(LZ4_DEBUG) || LZ4_DEBUG < 1
#undef assert
#endif

static inline __attribute__((always_inline))
void *lz4_sh4_copy(void *dst, const void *src, size_t bytes) {
    /* LZ4 expects small constant copies to inline. Neither address is
       necessarily word-aligned, even when the block itself is aligned. */
    if(__builtin_constant_p(bytes) && bytes <= 16) {
        unsigned char *out = dst;
        const unsigned char *in = src;

#pragma GCC unroll 16
        for(size_t i = 0; i < bytes; ++i)
            out[i] = in[i];
        return dst;
    }

    /* Use the function forms to avoid duplicating SH4ZAM dispatch in
       each specialization of the codec. */
    return (shz_memcpy)(dst, src, bytes);
}

#define LZ4_memcpy lz4_sh4_copy
#define LZ4_memmove (shz_memmove)
#define LZ4_memset (shz_memset)

#endif

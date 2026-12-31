/* Copyright (C) 2026 Joseph Black */
#include "../src/plane_copy.h"
#include <stdio.h>

/* Exercise the native aligned copies and byte fallback. Compare every byte,
   including both guards; a host build alone never executes the SH-4 paths. */
static _Alignas(32) uint8_t source[8192 + 96], destination[sizeof(source)];

int main(void) {
    static const unsigned offsets[] = {0, 1, 4, 8, 16, 24};
    static const unsigned lengths[] = {31, 32, 40, 96, 128, 160, 512, 8192};
    for(size_t i = 0; i < sizeof(source); ++i)
        source[i] = (uint8_t)(i * 31u ^ (i >> 4));

    unsigned cases = 0;
    for(size_t a = 0; a < sizeof(offsets)/sizeof(*offsets); ++a) {
        for(size_t b = 0; b < sizeof(offsets)/sizeof(*offsets); ++b) {
            for(size_t k = 0; k < sizeof(lengths)/sizeof(*lengths); ++k) {
                uint8_t *dst = destination + 32 + offsets[a];
                const uint8_t *src = source + offsets[b];
                const size_t n = lengths[k];
                memset(dst - 1, 0x55, n + 2);
                const unsigned before = __builtin_sh_get_fpscr();
                sfd_copy_plane(dst, src, n);
                if(__builtin_sh_get_fpscr() != before || dst[-1] != 0x55 ||
                   dst[n] != 0x55 || memcmp(dst, src, n)) {
                    printf("SFD plane copy failed: dst+%u src+%u bytes=%zu\n",
                        offsets[a], offsets[b], n);
                    return 1;
                }
                ++cases;
            }
        }
    }
    /* A chroma tile may start eight bytes into a cache line. */
    for(size_t stride = 80; stride <= 640; stride += 8) {
        for(size_t offset = 0; offset < 32; offset += 8) {
            uint8_t *dst = destination + 32;
            const uint8_t *src = source + offset;
            memset(destination, 0x55, 128);
            const unsigned before = __builtin_sh_get_fpscr();
            uint8_t *end = sfd_pack_yuv_tile(dst, src, stride);
            if(end != dst + 64 || __builtin_sh_get_fpscr() != before)
                return 1;
            for(size_t i = 0; i < 128; ++i) {
                uint8_t expected = i < 32 || i >= 96 ? 0x55 :
                    src[(i - 32) / 8 * stride + i % 8];
                if(destination[i] != expected) {
                    printf("SFD tile failed: pitch=%zu offset=%zu byte=%zu\n",
                        stride, offset, i);
                    return 1;
                }
            }
            ++cases;
        }
    }
    printf("SFD plane copy: %u cases passed\n", cases);
    return 0;
}

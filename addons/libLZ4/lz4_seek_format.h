/* KallistiOS ##version##
   Private wire constants shared by the KLZS reader and host packer. */
#ifndef KOS_LZ4_SEEK_FORMAT_H
#define KOS_LZ4_SEEK_FORMAT_H

#include <stdint.h>

#define KLS_MAGIC "KLZS"
#define KLS_HEADER 24u
#define KLS_ENTRY 8u
#define KLS_SECTOR 2048u
#define KLS_MIN 4096u
#define KLS_MAX 65536u

static inline uint32_t kls_pad(uint32_t n) {
    return (n + KLS_SECTOR - 1) & ~(KLS_SECTOR - 1);
}

static inline uint32_t kls_get(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline void kls_put(uint8_t *p, uint32_t n) {
    for(unsigned i = 0; i < 4; ++i)
        p[i] = n >> (8 * i);
}
#endif

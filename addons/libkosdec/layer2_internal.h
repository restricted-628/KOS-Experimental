/* Private primitives shared by the two Layer II decoders. */
#ifndef KOSDEC_LAYER2_INTERNAL_H
#define KOSDEC_LAYER2_INTERNAL_H
#include <stdbool.h>

/* Three samples per codeword. Dispatch once so SH-4 can use constant
   divisors. Reject unused codes before extracting any digits. */
static inline bool layer2_triplet(unsigned code, unsigned levels, unsigned out[3]) {
#define UNPACK(n) do { \
    if(code >= (n)*(n)*(n)) return false; \
    unsigned pair = code / (n); \
    out[0] = code - pair * (n); \
    out[2] = pair / (n); \
    out[1] = pair - out[2] * (n); \
    return true; \
} while(0)
    switch(levels) {
        case 3: UNPACK(3);
        case 5: UNPACK(5);
        case 9: UNPACK(9);
        default: return false;
    }
#undef UNPACK
}

/* Each synthesis step writes 64 floats at a 64-float boundary. All
   32 output samples use the same 16 contiguous spans of history. */
static inline void layer2_window_rows(const float *history, unsigned head,
                                      const float *rows[16]) {
    for(unsigned i = 0; i < 16; i += 2) {
        unsigned start = head + 64 * i;
        rows[i] = history + (start & 1023);
        rows[i + 1] = history + ((start + 96) & 1023);
    }
}

#ifdef __sh__
#ifndef LAYER2_FMAC
#define SHZ_SH4_DOT_FIPR
#include <sh4zam/shz_scalar.h>
#if SHZ_BACKEND != SHZ_SH4
#error Layer II FIPR synthesis requires the SH4ZAM single-precision SH-4 backend
#endif
#endif

static inline float layer2_mac(float a, float b, float c) {
    register float first __asm__("fr0") = a;
    __asm__("fmac %1,%2,%0" : "+f"(c) : "f"(first), "f"(b));
    return c;
}

static inline __attribute__((always_inline)) float layer2_accumulate(float sum,
    float a0, float a1, float a2, float a3, float b0, float b1, float b2, float b3) {
#ifdef LAYER2_FMAC
    sum = layer2_mac(a0, b0, sum);
    sum = layer2_mac(a1, b1, sum);
    sum = layer2_mac(a2, b2, sum);
    return layer2_mac(a3, b3, sum);
#else
    /* The pinned SH4ZAM helper places y,x,w,z in physical FIPR lanes. */
    return sum + shz_dot8f(a1, a0, a3, a2, b1, b0, b3, b2);
#endif
}

/* A post-increment load keeps the SH-4 compiler from building eight
   independent address streams and spilling them around every dot. */
#define LAYER2_LOAD(ptr, a, b, c, d) \
    __asm__("fmov.s @%4+,%0\n\tfmov.s @%4+,%1\n\t" \
            "fmov.s @%4+,%2\n\tfmov.s @%4+,%3" \
            : "=f"(a), "=f"(b), "=f"(c), "=f"(d), "+r"(ptr) : : "memory")

static inline __attribute__((always_inline)) float layer2_cosine(const float *a, const float *b) {
    float sum = 0;
#pragma GCC unroll 8
    for(unsigned i = 0; i < 8; ++i) {
        float a0, a1, a2, a3, b0, b1, b2, b3;
        LAYER2_LOAD(a, a0, a1, a2, a3);
        LAYER2_LOAD(b, b0, b1, b2, b3);
        sum = layer2_accumulate(sum, a0, a1, a2, a3, b0, b1, b2, b3);
    }
    return sum;
}

static inline __attribute__((always_inline)) float layer2_window(const float *a, const float *rows[16], unsigned i) {
    float sum = 0;
#pragma GCC unroll 4
    for(unsigned j = 0; j < 4; ++j) {
        float a0, a1, a2, a3, b0, b1, b2, b3;
        const float *row;
        LAYER2_LOAD(a, a0, a1, a2, a3);
        __asm__("mov.l @%4+,%5\n\tfmov.s @(r0,%5),%0\n\t"
                "mov.l @%4+,%5\n\tfmov.s @(r0,%5),%1\n\t"
                "mov.l @%4+,%5\n\tfmov.s @(r0,%5),%2\n\t"
                "mov.l @%4+,%5\n\tfmov.s @(r0,%5),%3"
                : "=f"(b0), "=f"(b1), "=f"(b2), "=f"(b3),
                  "+&r"(rows), "=&r"(row)
                : "z"(i * sizeof(float)) : "memory");
        sum = layer2_accumulate(sum, a0, a1, a2, a3, b0, b1, b2, b3);
    }
    return sum;
}
#undef LAYER2_LOAD
#endif
#endif

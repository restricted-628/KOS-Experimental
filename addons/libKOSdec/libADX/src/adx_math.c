/* Copyright (C) 2026 Joseph Black */
/* Block ADX prediction and PCM conversion. */
#include "adx_math.h"
#include <sh4zam/shz_cdefs.h>
#if !defined(__sh__)
# if !defined(MEDIA_ADX_MATH_HOST_TEST)
#  error "Non-SH execution requires explicit test-only primitive emulation"
# endif
# include <math.h>
# include <string.h>
/* Emulate DN=1 only for host tests. No target call or runtime fallback. */
static inline float flush_subnormal(float x) {
    uint32_t bits;
    memcpy(&bits, &x, sizeof(bits));
    if((bits & UINT32_C(0x7fffffff)) < UINT32_C(0x00800000)) {
        bits &= UINT32_C(0x80000000);
        memcpy(&x, &bits, sizeof(x));
    }
    return x;
}
#endif

/* Pinned shz_fmaf is a*b+c, separately rounded under our strict flags.
   This narrowly owned native primitive explicitly selects one-round FMAC. */
SHZ_FORCE_INLINE float multiply_add(float a, float b, float c) {
#if defined(__sh__)
    register float first __asm__("fr0") = a;
    __asm__("fmac %1,%2,%0" : "+f"(c) : "f"(first), "f"(b));
    return c;
#else
    return flush_subnormal(fmaf(a, b, c));
#endif
}

SHZ_FORCE_INLINE float multiply(float a, float b) {
    float result = a * b;
#if !defined(__sh__)
    result = flush_subnormal(result);
#endif
    return result;
}

/* Finite domain is established by coefficient admission and bounded jobs.
   Test representable endpoints BEFORE the signed conversion. */
SHZ_FORCE_INLINE int16_t pcm16(float scaled, unsigned *clips) {
    /* Compare against the last in-range binary32 value. SH-4 can use
       FCMP/GT alone for each bound. INT32_MIN itself is representable. */
    if(scaled > 0x1.fffffep30f) {
        ++*clips;
        return INT16_MAX;
    }
    if(scaled < -0x1p31f) {
        ++*clips;
        return INT16_MIN;
    }
    return (int16_t)((int32_t)scaled >> 16);
}

struct predictor {
    float c0, c1;
    float latest, preceding;
};

/* Signed four-bit residuals in the predictor's exact Q16 domain. */
static const float residual_q16[16] = {
     0x0p16f,  0x1p16f,  0x2p16f,  0x3p16f,  0x4p16f,  0x5p16f,  0x6p16f,  0x7p16f,
    -0x8p16f, -0x7p16f, -0x6p16f, -0x5p16f, -0x4p16f, -0x3p16f, -0x2p16f, -0x1p16f
};

#ifdef __sh__
/* Interleave both predictors with input extraction and PCM stores. The
   floating history never sees saturation. Use the C path when a block has
   a partial output or contains unpublished samples. */
#define ADX_PAIR(a,b) { (a)*65536.0f, (b)*65536.0f }
#define ADX_ROW(a) { ADX_PAIR(a,0), ADX_PAIR(a,1), ADX_PAIR(a,2), ADX_PAIR(a,3), \
    ADX_PAIR(a,4), ADX_PAIR(a,5), ADX_PAIR(a,6), ADX_PAIR(a,7), ADX_PAIR(a,-8), \
    ADX_PAIR(a,-7), ADX_PAIR(a,-6), ADX_PAIR(a,-5), ADX_PAIR(a,-4), \
    ADX_PAIR(a,-3), ADX_PAIR(a,-2), ADX_PAIR(a,-1) }
static const float pairs[16][16][2] __attribute__((aligned(32))) = {
    ADX_ROW(0), ADX_ROW(1), ADX_ROW(2), ADX_ROW(3),
    ADX_ROW(4), ADX_ROW(5), ADX_ROW(6), ADX_ROW(7),
    ADX_ROW(-8), ADX_ROW(-7), ADX_ROW(-6), ADX_ROW(-5),
    ADX_ROW(-4), ADX_ROW(-3), ADX_ROW(-2), ADX_ROW(-1)
};
#undef ADX_PAIR
#undef ADX_ROW
static inline void expand_full(struct predictor *p, const uint8_t *in, float scale,
                               int16_t *pcm, unsigned stride, unsigned *clips) {
    unsigned n = 8;
    int v;
    float x = p->latest, y = p->preceding;
    unsigned count = *clips;
    /* Keep both copies visible to GCC for SH branch and pool distances.
       FTRC saturates to the signed endpoints under the required masked
       traps profile. Count overflows separately, including exact INT32_MIN
       in the in-range set. Neither conversion changes float feedback. */
#define ADX_DECODE_PAIR \
        "mov.b @%[in]+,r0\n\t" "fmul %[c1],%[y]\n\t" \
        "extu.b r0,r0\n\t" "fmov %[c0],fr0\n\t" \
        "shll2 r0\n\t" "add r0,r0\n\t" \
        "fmac fr0,%[x],%[y]\n\t" "add %[lut],r0\n\t" \
        "fmov.s @r0+,fr1\n\t" "fmov.s @r0,fr2\n\t" \
        "fmul %[c1],%[x]\n\t" "fmov %[scale],fr0\n\t" \
        "fmac fr0,fr1,%[y]\n\t" "fmov %[c0],fr0\n\t" \
        "fmac fr0,%[y],%[x]\n\t" \
        "fcmp/gt %[hi],%[y]\n\t" "fmov %[scale],fr0\n\t" \
        "addc %[zero],%[count]\n\t" "fcmp/gt %[y],%[lo]\n\t" \
        "fmac fr0,fr2,%[x]\n\t" "addc %[zero],%[count]\n\t" \
        "ftrc %[y],fpul\n\t" \
        "fcmp/gt %[hi],%[x]\n\t" "addc %[zero],%[count]\n\t" \
        "sts fpul,%[v]\n\t" "ftrc %[x],fpul\n\t" \
        "swap.w %[v],%[v]\n\t" "fcmp/gt %[x],%[lo]\n\t" \
        "mov.w %[v],@%[out]\n\t" "add %[step],%[out]\n\t" \
        "sts fpul,%[v]\n\t" "addc %[zero],%[count]\n\t" \
        "swap.w %[v],%[v]\n\t" "mov.w %[v],@%[out]\n\t" \
        "add %[step],%[out]\n\t"
    __asm__ volatile(
        "1:\n\t"
        ADX_DECODE_PAIR
        ADX_DECODE_PAIR
        "dt %[n]\n\t" "bf 1b"
        : [in] "+&r"(in), [out] "+&r"(pcm), [x] "+&f"(x), [y] "+&f"(y),
          [n] "+&r"(n), [count] "+&r"(count), [v] "=&r"(v)
        : [step] "r"(stride * 2), [zero] "r"(0), [lut] "r"(pairs),
          [hi] "f"(0x1.fffffep30f), [lo] "f"(-0x1p31f), [c0] "f"(p->c0),
          [c1] "f"(p->c1), [scale] "f"(scale)
        : "fr0","fr1","fr2","r0","t","fpul","memory");
#undef ADX_DECODE_PAIR
    p->latest = x;
    p->preceding = y;
    *clips = count;
}
#endif

SHZ_FORCE_INLINE void expand_block(struct predictor *p, const uint8_t block[18],
                                  unsigned frames, unsigned visible, int16_t *pcm,
                                  unsigned stride, unsigned *clips) {
    /* Encoding 3 uses 13 scale bits; the high control bit was checked above. */
    unsigned scale_word = (unsigned)block[0] * 256u + block[1];
    float scale = (float)((scale_word & 0x1fffu) + 1u);
#ifdef __sh__
    if(visible == 32) {
        expand_full(p, block + 2, scale, pcm, stride, clips);
        return;
    }
#endif
    float h1 = p->latest;
    float h2 = p->preceding;
    /* Consume the visible prefix in pairs. A byte supplies two residuals.
       Alternate the histories so the second predictor sees the original
       floating-point result even when its PCM representation clipped. */
    unsigned i = 0;
    for(; i + 1 < visible; i += 2) {
        unsigned packed = block[2 + i / 2];
        float first = multiply(p->c1, h2);
        first = multiply_add(p->c0, h1, first);
        h2 = multiply_add(scale, residual_q16[packed >> 4], first);
        float second = multiply(p->c1, h1);
        second = multiply_add(p->c0, h2, second);
        h1 = multiply_add(scale, residual_q16[packed & 15], second);
        pcm[i * stride] = pcm16(h2, clips);
        pcm[(i + 1) * stride] = pcm16(h1, clips);
    }
    /* Odd visible tails and hidden padding still advance prediction. */
    for(; i < frames; ++i) {
        unsigned packed = block[2 + i / 2];
        float residual = residual_q16[(packed >> ((i & 1) ? 0 : 4)) & 15];
        float value = multiply(p->c1, h2);
        value = multiply_add(p->c0, h1, value);
        value = multiply_add(scale, residual, value);
        if(i < visible)
            pcm[i * stride] = pcm16(value, clips);
        h2 = h1;
        /* The predictor feeds back the float even if the emitted PCM clipped. */
        h1 = value;
    }
    p->latest = h1;
    p->preceding = h2;
}

SHZ_FORCE_INLINE int channel_job(const uint8_t *blocks, unsigned frames,
                                 unsigned visible, const int16_t q12[2],
                                 int16_t history[2], int16_t *pcm, unsigned stride,
                                 unsigned maximum) {
    if(!blocks || !q12 || !history || (!pcm && visible) || !frames ||
       frames > maximum || visible > frames || (stride != 1 && stride != 2))
        return -1;
    if(q12[0] < 0 || q12[0] > 8192 || q12[1] < -4096 || q12[1] > 0)
        return -1;
    /* With the admitted individual bounds, this places both predictor poles
       at or inside the unit circle for a multi-block job. */
    if(frames > 32 && q12[0] + q12[1] > 4096)
        return -1;
    for(unsigned i = 0; i < frames; i += 32)
        if(blocks[i / 32 * 18 * stride] & 0x80)
            return -1;

    struct predictor p = {
        .c0 = (float)q12[0] * 0x1p-12f,
        .c1 = (float)q12[1] * 0x1p-12f,
        .latest = (float)history[0] * 0x1p16f,
        .preceding = (float)history[1] * 0x1p16f,
    };
    unsigned clips = 0;
    for(unsigned i = 0; i < frames; i += 32) {
        unsigned count = frames - i < 32 ? frames - i : 32;
        unsigned copy = i < visible ? visible - i : 0;
        if(copy > count)
            copy = count;
        expand_block(&p, blocks + i / 32 * 18 * stride, count, copy,
                     copy ? pcm + i * stride : pcm, stride, &clips);
    }
    unsigned ignored = 0;
    history[0] = pcm16(p.latest, &ignored);
    history[1] = pcm16(p.preceding, &ignored);
    return (int)clips;
}

int media_adx_channel_group(const uint8_t block[18], unsigned frames,
                            const int16_t q12[2], int16_t history[2],
                            int16_t *pcm, unsigned stride) {
    return channel_job(block, frames, frames, q12, history, pcm, stride, 32);
}

int media_adx_channel_job(const uint8_t *blocks, unsigned decode_frames,
                         unsigned visible_frames, const int16_t q12[2],
                         int16_t history[2], int16_t *pcm, unsigned stride) {
    return channel_job(blocks, decode_frames, visible_frames, q12, history,
                       pcm, stride, MEDIA_ADX_JOB_MAX_FRAMES);
}

#ifdef MEDIA_ADX_MATH_TEST_INTERNAL
int16_t media_adx_test_pcm(float scaled, unsigned *clips) {
    return pcm16(scaled, clips);
}
float media_adx_test_mac(float a, float b, float c) {
    return multiply_add(a, b, c);
}
#endif

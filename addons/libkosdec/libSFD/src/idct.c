/*
 * SH-4 IDCT for the libSFD float coefficient domain.
 * Copyright (c) 2026 Falco Girgis (original SH4ZAM implementation)
 * Copyright (c) 2026 Joseph Black (libSFD float integration)
 */
#include "idct.h"
#include <sh4zam/shz_matrix.h>

/* sqrt(2)*cos(k*pi/16), rounded by the compiler to binary32. The odd
   matrix is column-major. Native type alignment applies to this object. */
#define C1 1.3870398453221475f
#define C2 1.3065629648763766f
#define C3 1.1758756024193588f
#define C5 0.78569495838710235f
#define C6 0.54119610014619712f
#define C7 0.27589937928294306f
static const shz_mat4x4_t odd_basis = { .elem = {
     C1,  C3,  C5,  C7,
     C3, -C7, -C1, -C5,
     C5, -C1,  C7,  C3,
     C7, -C5,  C3, -C1
} };

static inline void transform(const float *a, size_t stride, float out[8]) {
    float p = a[0] + a[4 * stride];
    float q = a[0] - a[4 * stride];
    float r = C2 * a[2 * stride] + C6 * a[6 * stride];
    float s = C6 * a[2 * stride] - C2 * a[6 * stride];
    shz_vec4_t odd = shz_xmtrx_transform_vec4(shz_vec4_init(
        a[stride], a[3 * stride], a[5 * stride], a[7 * stride]));
    out[0] = p + r + odd.x;
    out[7] = p + r - odd.x;
    out[1] = q + s + odd.y;
    out[6] = q + s - odd.y;
    out[2] = q - s + odd.z;
    out[5] = q - s - odd.z;
    out[3] = p - r + odd.w;
    out[4] = p - r - odd.w;
}

static inline float round_float_residual(float biased) {
    float rounded = shz_truncf(biased);
    return rounded == 0.0f ? 0.0f : rounded;
}

#ifdef __sh__
/* Apply the same butterfly as transform() to contiguous rows. The first
   pass transposes its stores so both passes can use post-increment loads.
   FV4 holds the odd terms. Keep the even products separately rounded.
   Output order is fr7,fr3,fr2,fr15,fr5,fr4,fr14,fr1. */
#define SFD_IDCT_FINISH \
    "fmov fr0,fr15\n\t" \
    "fmov fr3,fr2\n\t"      "fadd fr1,fr0\n\t" \
    "fsub fr1,fr15\n\t"     "fadd fr14,fr3\n\t" \
    "fsub fr14,fr2\n\t"     "fmov fr0,fr1\n\t" \
    "fmov fr3,fr14\n\t"     "fadd fr4,fr0\n\t" \
    "fsub fr4,fr1\n\t"      "fadd fr5,fr3\n\t" \
    "fsub fr5,fr14\n\t"     "fmov fr2,fr4\n\t" \
    "fmov fr15,fr5\n\t"     "fadd fr6,fr2\n\t" \
    "fsub fr6,fr4\n\t"      "fadd fr7,fr15\n\t" \
    "fsub fr7,fr5\n\t"      "fmov fr0,fr7\n\t"
#define SFD_IDCT_ROW \
    "fmov.s @%[in]+,fr0\n\t" "fmov.s @%[in]+,fr4\n\t" \
    "fmov.s @%[in]+,fr1\n\t" "fmov.s @%[in]+,fr5\n\t" \
    "fmov.s @%[in]+,fr2\n\t" "fmov.s @%[in]+,fr6\n\t" \
    "fmov.s @%[in]+,fr3\n\t" "fmov.s @%[in]+,fr7\n\t" \
    "fmov fr1,fr14\n\t"     "fmov fr3,fr15\n\t" \
    "fmul %[c2],fr1\n\t"    "fmul %[c6],fr3\n\t" \
    "fmul %[c6],fr14\n\t"   "fmul %[c2],fr15\n\t" \
    "ftrv xmtrx,fv4\n\t" \
    "fadd fr3,fr1\n\t"      "fsub fr15,fr14\n\t" \
    "fmov fr0,fr3\n\t"      "fadd fr2,fr0\n\t" \
    "fsub fr2,fr3\n\t"      SFD_IDCT_FINISH
#define SFD_IDCT_CLOBBERS "fr0","fr1","fr2","fr3","fr4","fr5","fr6","fr7","fr14","fr15","memory"
#define SFD_STORE_ROW(reg) "fmov.s " #reg ",@%[out]\n\tadd #32,%[out]\n\t"
/* Scaling by 1/8 is exact for admitted coefficients. Choose the signed
   half bias before truncating the result to a 16-bit residual. */
#define SFD_STORE_COLUMN(reg) \
    "fcmp/gt " #reg ",%[zero]\n\t" \
    "bf.s 1f\n\t" "fmov %[pos],fr6\n\t" "fmov %[neg],fr6\n\t" \
    "1: fmac fr0," #reg ",fr6\n\t" \
    "ftrc fr6,fpul\n\t" "sts fpul,%[v]\n\t" \
    "mov.w %[v],@%[out]\n\t" "add #16,%[out]\n\t"

/* Up to zigzag slot 9, only the first four coefficients on each
   axis and the MPEG-2 mismatch corner can be occupied. Supply the
   last odd input separately in the column pass. */
#define SFD_IDCT_LOW(last) \
    "fmov.s @%[in]+,fr0\n\t" "fmov.s @%[in]+,fr4\n\t" \
    "fmov.s @%[in]+,fr1\n\t" "fmov.s @%[in]+,fr5\n\t" \
    "fldi0 fr6\n\t"         last \
    "fmov fr1,fr14\n\t"     "fmul %[c2],fr1\n\t" \
    "fmul %[c6],fr14\n\t"   "ftrv xmtrx,fv4\n\t" \
    "fmov fr0,fr3\n\t"      SFD_IDCT_FINISH

#define SFD_LOW_STORE(reg) "fmov.s " #reg ",@%[out]\n\tadd #16,%[out]\n\t"
SHZ_FORCE_INLINE void idct_low_first(const float *coeff, float *transposed, unsigned span) {
    /* With only the first three zigzag slots (DC, x and y), row
       zero alone needs a butterfly. Each subsequent row transforms to
       eight copies of its first coefficient. The mismatch corner
       is still applied separately during the column pass. */
    unsigned rows = span <= 3 ? 1 : 3;
    for(unsigned y = 0; y < rows; ++y) {
        float *out = transposed + y;
        __asm__ volatile(SFD_IDCT_LOW("fldi0 fr7\n\t")
            SFD_LOW_STORE(fr7) SFD_LOW_STORE(fr3) SFD_LOW_STORE(fr2) SFD_LOW_STORE(fr15)
            SFD_LOW_STORE(fr5) SFD_LOW_STORE(fr4) SFD_LOW_STORE(fr14) SFD_LOW_STORE(fr1)
            : [in] "+&r"(coeff), [out] "+&r"(out)
            : [c2] "f"(C2), [c6] "f"(C6)
            : SFD_IDCT_CLOBBERS);
        coeff += 4;
    }
    if(rows == 1) {
        for(unsigned i = 0; i < 8; ++i) {
            transposed[4*i + 1] = coeff[0];
            transposed[4*i + 2] = 0;
            transposed[4*i + 3] = 0;
        }
        return;
    }
    /* The fourth row can only have DC. */
    for(unsigned i = 0; i < 8; ++i)
        transposed[4*i + 3] = coeff[0];
}
#undef SFD_LOW_STORE

static inline void idct_first(const float *coeff, float *transposed) {
    for(unsigned y = 0; y < 8; ++y) {
        float *out = transposed + y;
        __asm__ volatile(SFD_IDCT_ROW
            SFD_STORE_ROW(fr7) SFD_STORE_ROW(fr3) SFD_STORE_ROW(fr2) SFD_STORE_ROW(fr15)
            SFD_STORE_ROW(fr5) SFD_STORE_ROW(fr4) SFD_STORE_ROW(fr14) SFD_STORE_ROW(fr1)
            : [in] "+&r"(coeff), [out] "+&r"(out)
            : [c2] "f"(C2), [c6] "f"(C6)
            : SFD_IDCT_CLOBBERS);
    }
}

static inline void idct_sh4(const float *coeff, int16_t *residual) {
    float transposed[64];
    idct_first(coeff, transposed);
    const float *in = transposed;
    for(unsigned x = 0; x < 8; ++x) {
        int16_t *out = residual + x;
        int v;
        __asm__ volatile(SFD_IDCT_ROW
            "fmov %[scale],fr0\n\t"
            SFD_STORE_COLUMN(fr7) SFD_STORE_COLUMN(fr3) SFD_STORE_COLUMN(fr2) SFD_STORE_COLUMN(fr15)
            SFD_STORE_COLUMN(fr5) SFD_STORE_COLUMN(fr4) SFD_STORE_COLUMN(fr14) SFD_STORE_COLUMN(fr1)
            : [in] "+&r"(in), [out] "+&r"(out), [v] "=&r"(v)
            : [c2] "f"(C2), [c6] "f"(C6), [scale] "f"(0.125f),
              [zero] "f"(0.0f), [pos] "f"(0.5f), [neg] "f"(-0.5f)
            : SFD_IDCT_CLOBBERS, "fpul", "t");
    }
}

/* Apply prediction after the signed rounding step. A single unsigned
   comparison catches both ends of the byte range. For outliers, negc
   materializes 0 or -1 from the sign comparison. */
/* Start signed rounding while the previous value is in FPUL. The
   prediction load and integer conversion fill the gap before FTRC. */
#define SFD_SIGNED_ROUND(reg) \
    "fcmp/gt " #reg ",%[zero]\n\t" \
    "bf.s 1f\n\t" "fmov %[pos],fr6\n\t" "fmov %[neg],fr6\n\t" \
    "1: fmac fr0," #reg ",fr6\n\t"
#define SFD_READ_PIXEL \
    "mov.b @%[out],%[px]\n\t" "sts fpul,%[v]\n\t" "extu.b %[px],%[px]\n\t"
#define SFD_ADD_PIXEL \
    "add %[px],%[v]\n\t" "cmp/hi %[limit],%[v]\n\t" \
    "bf 2f\n\t" "cmp/pz %[v]\n\t" "negc %[nil],%[v]\n\t" \
    "2: mov.b %[v],@%[out]\n\t" "add %[stride],%[out]\n\t"
#define SFD_ADD_NEXT(reg) \
    SFD_SIGNED_ROUND(reg) SFD_READ_PIXEL "ftrc fr6,fpul\n\t" SFD_ADD_PIXEL

#define SFD_ADD_OUTPUT(...) \
    "fmov %[scale],fr0\n\t" \
    SFD_SIGNED_ROUND(fr7) "ftrc fr6,fpul\n\t" \
    SFD_ADD_NEXT(fr3) SFD_ADD_NEXT(fr2) SFD_ADD_NEXT(fr15) \
    SFD_ADD_NEXT(fr5) SFD_ADD_NEXT(fr4) SFD_ADD_NEXT(fr14) SFD_ADD_NEXT(fr1) \
    SFD_READ_PIXEL SFD_ADD_PIXEL \
    : [in] "+&r"(in), [out] "+&r"(out), [v] "=&r"(v), [px] "=&r"(px) \
    : [c2] "f"(C2), [c6] "f"(C6), [scale] "f"(0.125f), \
      [zero] "f"(0.0f), [pos] "f"(0.5f), [neg] "f"(-0.5f), \
      [limit] "r"(255), [nil] "r"(0), [stride] "r"(stride) __VA_OPT__(,) __VA_ARGS__ \
    : SFD_IDCT_CLOBBERS, "fpul", "t"

static void idct_add(float *transposed, const float *coeff, uint8_t *dst, unsigned stride) {
    idct_first(coeff, transposed);
    const float *in = transposed;
    for(unsigned x = 0; x < 8; ++x) {
        uint8_t *out = dst + x;
        int v, px;
        __asm__ volatile(SFD_IDCT_ROW
            SFD_ADD_OUTPUT());
    }
}

/* MPEG-2 mismatch control may populate only (7,7) outside the
   low triangle. The first transform of [0,...,0,1] is the final
   basis column, mirrored and negated. Carry it into the last odd
   input of each column without filling the other four rows. */
static const float *sfd_last_row(const float *coeff) {
    static const float zero[8] = {0};
    static const float one[8] = {C7, -C5, C3, -C1, C1, -C3, C5, -C7};
    return coeff[63] == 0 ? zero : one;
}

static void idct_add_low(float *transposed, const float *coeff, uint8_t *dst, unsigned stride,
                         unsigned span) {
    const float *last = sfd_last_row(coeff);
    idct_low_first(coeff, transposed, span);
    const float *in = transposed;
    for(unsigned x = 0; x < 8; ++x) {
        uint8_t *out = dst + x;
        int v, px;
        __asm__ volatile(SFD_IDCT_LOW("fmov.s @%[last],fr7\n\t")
            SFD_ADD_OUTPUT([last] "r"(last + x)));
    }
}

/* Intra pixels have no prediction. Every negative result clamps to
   zero even with the optional subtraction of 16, so the positive
   rounding bias works for the entire column. Keep the subtraction
   after truncation to preserve the original half-step behavior. */
/* Overlap the next multiply and conversion with saturation of the
   previous pixel. FR7 becomes scratch once its first product is issued.
   Drain FPUL before the next FTRC. No change to rounding or store order. */
#define SFD_ROUND(src, tmp) \
    "fmov %[pos]," #tmp "\n\t" "fmac fr0," #src "," #tmp "\n\t"
#define SFD_CLAMP_STORE \
    "cmp/hi %[limit],%[v]\n\t" \
    "bf 2f\n\t" "cmp/pz %[v]\n\t" "negc %[nil],%[v]\n\t" \
    "2: mov.b %[v],@%[out]\n\t" "add %[stride],%[out]\n\t"
#define SFD_PUT_NEXT(tmp) \
    "sts fpul,%[v]\n\t" "ftrc " #tmp ",fpul\n\t" \
    "sub %[bias],%[v]\n\t" SFD_CLAMP_STORE

#define SFD_PUT_OUTPUT(...) \
    "fmov %[scale],fr0\n\t" \
    SFD_ROUND(fr7,fr6) SFD_ROUND(fr3,fr7) "ftrc fr6,fpul\n\t" \
    SFD_ROUND(fr2,fr6) SFD_PUT_NEXT(fr7) \
    SFD_ROUND(fr15,fr7) SFD_PUT_NEXT(fr6) \
    SFD_ROUND(fr5,fr6) SFD_PUT_NEXT(fr7) \
    SFD_ROUND(fr4,fr7) SFD_PUT_NEXT(fr6) \
    SFD_ROUND(fr14,fr6) SFD_PUT_NEXT(fr7) \
    SFD_ROUND(fr1,fr7) SFD_PUT_NEXT(fr6) \
    SFD_PUT_NEXT(fr7) \
    "sts fpul,%[v]\n\t" "sub %[bias],%[v]\n\t" SFD_CLAMP_STORE \
    : [in] "+&r"(in), [out] "+&r"(out), [v] "=&r"(v) \
    : [c2] "f"(C2), [c6] "f"(C6), [scale] "f"(0.125f), \
      [pos] "f"(0.5f), [bias] "r"(bias), \
      [limit] "r"(255), [nil] "r"(0), [stride] "r"(stride) __VA_OPT__(,) __VA_ARGS__ \
    : SFD_IDCT_CLOBBERS, "fpul", "t"

static void idct_put(float *transposed, const float *coeff, uint8_t *dst, unsigned stride, int bias) {
    idct_first(coeff, transposed);
    const float *in = transposed;
    for(unsigned x = 0; x < 8; ++x) {
        uint8_t *out = dst + x;
        int v;
        __asm__ volatile(SFD_IDCT_ROW
            SFD_PUT_OUTPUT());
    }
}

static void idct_put_low(float *transposed, const float *coeff, uint8_t *dst, unsigned stride,
                         int bias, unsigned span) {
    const float *last = sfd_last_row(coeff);
    idct_low_first(coeff, transposed, span);
    const float *in = transposed;
    for(unsigned x = 0; x < 8; ++x) {
        uint8_t *out = dst + x;
        int v;
        __asm__ volatile(SFD_IDCT_LOW("fmov.s @%[last],fr7\n\t")
            SFD_PUT_OUTPUT([last] "r"(last + x)));
    }
}
#undef SFD_PUT_OUTPUT
#undef SFD_PUT_NEXT
#undef SFD_CLAMP_STORE
#undef SFD_ROUND
#undef SFD_ADD_OUTPUT
#undef SFD_SIGNED_ROUND
#undef SFD_READ_PIXEL
#undef SFD_ADD_PIXEL
#undef SFD_ADD_NEXT
#undef SFD_STORE_COLUMN
#undef SFD_STORE_ROW
#undef SFD_IDCT_CLOBBERS
#undef SFD_IDCT_ROW
#undef SFD_IDCT_FINISH
#undef SFD_IDCT_LOW
#endif

/* Constant output selection is specialized into each public entry. */
SHZ_FORCE_INLINE int idct_batch(const float *coeff, void *residual,
                                size_t count, int float_output) {
    if(count > 6 || (count && (!coeff || !residual)))
        return -1;
    if(!count)
        return 0;

    shz_mat4x4_t saved;
    float rows[64], column[8];
    shz_xmtrx_store_4x4(&saved);
    shz_xmtrx_load_4x4(&odd_basis);
    for(size_t block = 0; block < count; ++block) {
#ifdef __sh__
        if(!float_output) {
            idct_sh4(coeff + block * 64, (int16_t *)residual + block * 64);
            continue;
        }
#endif
        for(size_t y = 0; y < 8; ++y)
            transform(coeff + block * 64 + y * 8, 1, rows + y * 8);
        for(size_t x = 0; x < 8; ++x) {
            transform(rows + x, 8, column);
            for(size_t y = 0; y < 8; ++y) {
                float value = column[y] * 0.125f;
                /* Admitted domain gives |value| <= 16384, safely in range. */
                /* Preserve the legacy binary32 bias before truncation. This
                   is not mathematical nearest rounding at every half edge. */
                float biased = value + (value < 0.0f ? -0.5f : 0.5f);
                size_t index = block * 64 + y * 8 + x;
                if(float_output)
                    ((float *)residual)[index] = round_float_residual(biased);
                else
                    ((int16_t *)residual)[index] = (int16_t)biased;
            }
        }
    }
    shz_xmtrx_load_4x4(&saved);
    return 0;
}

void kosdec_sfd_private_idct_render(const float *coeff,
    const struct sfd_idct_target *targets, unsigned count, bool intra,
    float *scratch) {
#ifdef __sh__
    /* The parser has already validated the entire macroblock. Only
       leaf kernels run with the transform basis installed. */
    shz_mat4x4_t saved;
    shz_xmtrx_store_4x4(&saved);
    shz_xmtrx_load_4x4(&odd_basis);
    for(unsigned i = 0; i < count; ++i, coeff += 64) {
        const struct sfd_idct_target *t = &targets[i];
        if(intra) {
            if(t->low_span) idct_put_low(scratch, coeff, t->dst, t->stride, t->bias, t->low_span);
            else idct_put(scratch, coeff, t->dst, t->stride, t->bias);
        }
        else {
            if(t->low_span) idct_add_low(scratch, coeff, t->dst, t->stride, t->low_span);
            else idct_add(scratch, coeff, t->dst, t->stride);
        }
    }
    shz_xmtrx_load_4x4(&saved);
#else
    (void)scratch;
    int16_t residual[6 * 64];
    idct_batch(coeff, residual, count, 0);
    for(unsigned i = 0; i < count; ++i) {
        const struct sfd_idct_target *t = &targets[i];
        for(unsigned y = 0; y < 8; ++y) {
            uint8_t *out = t->dst + y * t->stride;
            for(unsigned x = 0; x < 8; ++x) {
                int v = residual[i*64 + 8*y+x] + (intra ? -t->bias : out[x]);
                out[x] = v < 0 ? 0 : v > 255 ? 255 : v;
            }
        }
    }
#endif
}

int kosdec_sfd_private_idct_batch(const float *coeff, int16_t *residual, size_t count) {
    return idct_batch(coeff, residual, count, 0);
}

int kosdec_sfd_private_idct_batch_f32(const float *coeff, float *residual, size_t count) {
    return idct_batch(coeff, residual, count, 1);
}

#ifdef MEDIA_MPEG_IDCT_TEST
static kosdec_sfd_private_idct_fn test_dense;

void kosdec_sfd_test_idct_override(kosdec_sfd_private_idct_fn transform) {
    test_dense = transform;
}

/* Orthonormal one-dimensional IDCT weights for output positions 0, 2, 4, 6.
   Each non-DC coefficient is cos((2*x+1)*k*pi/16)/2. Reflect the odd terms
   to obtain the complementary positions. */
#define N0 0.35355339059327376220f
#define N1 0.49039264020161522456f
#define N2 0.46193976625564337806f
#define N3 0.41573480615127261854f
#define N5 0.27778511650980111237f
#define N6 0.19134171618254488586f
#define N7 0.09754516100806413392f
static const shz_mat4x4_t normalized_even = { .elem = {
    N0, N0, N0, N0, N0, -N0, N0, -N0, N2, -N6, -N2, N6, N6, N2, -N6, -N2
} };
static const shz_mat4x4_t normalized_odd = { .elem = {
    N1, N5, -N7, -N3, N3, -N1, N5, N7, N5, N7, -N3, N1, N7, N3, N1, N5
} };

static void normalized_pass(const float *input, float *transpose) {
    shz_vec4_t even[8];
    shz_xmtrx_load_4x4(&normalized_even);
    for(unsigned y = 0; y < 8; ++y) {
        const float *p = input + 8 * y;
        even[y] = shz_xmtrx_transform_vec4(shz_vec4_init(p[0], p[4], p[2], p[6]));
    }
    shz_xmtrx_load_4x4(&normalized_odd);
    for(unsigned y = 0; y < 8; ++y) {
        const float *p = input + 8 * y;
        shz_vec4_t odd = shz_xmtrx_transform_vec4(shz_vec4_init(p[1], p[3], p[5], p[7]));
        const float e[] = {even[y].x, even[y].y, even[y].z, even[y].w};
        const float o[] = {odd.x, odd.y, odd.z, odd.w};
        for(unsigned i = 0; i < 4; ++i) {
            transpose[16 * i + y] = e[i] + o[i];
            transpose[8 * (7 - 2 * i) + y] = e[i] - o[i];
        }
    }
}

void kosdec_sfd_test_idct_normalized_f32(const float *coeff, float *residual) {
    shz_mat4x4_t saved;
    float transpose[64];
    shz_xmtrx_store_4x4(&saved);
    normalized_pass(coeff, transpose);
    normalized_pass(transpose, residual);
    shz_xmtrx_load_4x4(&saved);
    for(unsigned i = 0; i < 64; ++i)
        residual[i] = shz_truncf(residual[i] + 512.5f) - 512.0f;
}
#endif

int kosdec_sfd_private_idct_block_f32(const float *coeff, float *residual,
                                     enum kosdec_sfd_idct_class kind) {
    if(!coeff || !residual || (unsigned)kind > KOSDEC_SFD_IDCT_DENSE)
        return -1;
    if(kind == KOSDEC_SFD_IDCT_DENSE) {
#ifdef MEDIA_MPEG_IDCT_TEST
        if(test_dense) {
            test_dense(coeff, residual);
            return 0;
        }
#endif
        return kosdec_sfd_private_idct_batch_f32(coeff, residual, 1);
    }

    /* Both passes have a constant DC basis. The validated coefficient
       domain makes this scale exact, with the same bias and truncation
       as the dense path. Neither shortcut needs matrix state. */
    float sample = 0.0f;
    if(kind == KOSDEC_SFD_IDCT_DC) {
        float value = coeff[0] * 0.125f;
        sample = round_float_residual(value + (value < 0.0f ? -0.5f : 0.5f));
    }
    for(unsigned i = 0; i < 64; ++i)
        residual[i] = sample;
    return 0;
}

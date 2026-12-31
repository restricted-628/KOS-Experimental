/* Copyright (C) 2026 Joseph Black */
#ifndef KOSDEC_SFD_PICTURE_DECODER_H
#define KOSDEC_SFD_PICTURE_DECODER_H

/* Private to decoder.c: use its bounded workspace, IDCT and timing policy. */
#include "picture_codes.h"

struct sfd_coded_buffer {
    const uint8_t *data;
    size_t length, consumed;
    bool sealed;
};

struct sfd_picture {
    uint8_t *plane[3];
    struct kosdec_sfd_mpeg_timing timing;
};

struct sfd_picture_decoder {
    struct sfd_picture image[3];
    unsigned width, height, columns, rows;
    uint8_t intra_weights[64], inter_weights[64];
    /* Newest decoded reference is withheld until its B pictures drain. */
    int older, newest;
    struct sfd_reference_loan *held;
    bool default_inter, mpeg2, mpeg2_b;
};

struct sfd_bits {
    struct context *context;
    const uint8_t *bytes;
    size_t position, end;
};

enum {
    SFD_INTRA = 1, SFD_PATTERN = 2, SFD_BACKWARD = 4,
    SFD_FORWARD = 8, SFD_QUANT = 16,
    SFD_I = 1, SFD_P = 2, SFD_B = 3
};

struct sfd_motion {
    int x, y;
    unsigned residual_bits, vertical_bits;
    bool full_pixel;
};

struct sfd_slice {
    struct sfd_bits bits;
    float *coefficients;
    const uint8_t *scan;
    const uint16_t *signed_coeff;
    const float (*inter_values)[13];
    struct sfd_motion vector[2];
    const uint8_t *intra_weights, *inter_weights;
    float dc[3];
    unsigned scale, direction, cached_scale;
    const float (*intra_values)[64];
    bool default_inter, mpeg2;
    unsigned column, row;
};

static const uint8_t sfd_scan_order[64] = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
};

static unsigned sfd_peek16(const struct sfd_bits *bits) {
    size_t i = bits->position >> 3, count = bits->end >> 3;
    if(i >= count)
        return 0;
    unsigned window = (unsigned)bits->bytes[i] << 16;
    if(count - i >= 2)
        window |= (unsigned)bits->bytes[i + 1] << 8;
    if(count - i >= 3)
        window |= bits->bytes[i + 2];
    return (window >> (8 - (bits->position & 7))) & 0xffffu;
}

static unsigned sfd_bits_take(struct sfd_bits *bits, unsigned width) {
    if(width > bits->end - bits->position)
        media_mpeg_fail(bits->context, KOSDEC_SFD_MPEG_TRUNCATED);
    if(width == 1) {
        size_t pos = bits->position++;
        media_mpeg_tick(bits->context);
        return (bits->bytes[pos >> 3] >> (7 - (pos & 7))) & 1;
    }
    unsigned word = sfd_peek16(bits);
    bits->position += width;
    media_mpeg_tick(bits->context);
    return word >> (16 - width);
}

/* Each possible codeword expands to a disjoint interval in the lookahead. */
static int sfd_symbol(struct sfd_bits *bits, const struct sfd_code *book,
    unsigned count) {
    const unsigned word = sfd_peek16(bits);
    unsigned bound = 0, high = count;
    while(bound < high) {
        unsigned mid = bound + (high - bound) / 2;
        if(book[mid].prefix <= word)
            bound = mid + 1;
        else
            high = mid;
    }
    if(!bound)
        return -1;
    const struct sfd_code entry = book[bound - 1];
    unsigned width = 1 + (entry.field >> 12);
    if(width > bits->end - bits->position ||
       word - entry.prefix >= (1u << (16 - width)))
        return -1;
    bits->position += width;
    media_mpeg_tick(bits->context);
    return entry.field & 0xfffu;
}

#define SFD_SYMBOL(reader, name) sfd_symbol(reader, sfd_ ## name ## _codes, \
    sizeof(sfd_ ## name ## _codes) / sizeof(struct sfd_code))

/* Address increment one, zero motion and the common I/P modes all
   have a one-bit code. Read only that bit on the frequent path. */
static inline bool sfd_take_one(struct sfd_bits *bits) {
    size_t pos = bits->position;
    if(pos == bits->end || !(bits->bytes[pos >> 3] & (128u >> (pos & 7))))
        return false;
    bits->position = pos + 1;
    media_mpeg_tick(bits->context);
    return true;
}

static unsigned sfd_advance_mb(struct sfd_bits *bits, unsigned remaining) {
    unsigned step = 0;
    for(;;) {
        int code = sfd_take_one(bits) ? 1 : SFD_SYMBOL(bits, address);
        if(code < 0)
            return 0;
        if(code == 35) /* stuffing */
            continue;
        unsigned delta = code == 34 ? 33 : (unsigned)code;
        if(delta > remaining - step)
            return 0;
        step += delta;
        if(code != 34)
            return step;
    }
}

static void sfd_read_vector(struct sfd_bits *bits, struct sfd_motion *mv) {
    int *coords[2] = {&mv->x, &mv->y};
    for(unsigned axis = 0; axis < 2; ++axis) {
        unsigned bits_count = axis ? mv->vertical_bits : mv->residual_bits;
        const int unit = 1 << bits_count;
        if(sfd_take_one(bits))
            continue;
        /* Nonzero magnitudes 1, 2 and 3 are 01, 001 and 0001.
           Keep the generic reader for longer codes and short tails. */
        int symbol;
        if(bits->end - bits->position >= 16) {
            size_t pos = bits->position;
            const uint8_t *p = bits->bytes + (pos >> 3);
            unsigned word = (((unsigned)p[0] << 8) + p[1]) >> (8 - (pos & 7)) & 255;
            if(word >= 16) {
                symbol = word >= 64 ? 1 : word >= 32 ? 2 : 3;
                bits->position += symbol + 1;
                media_mpeg_tick(bits->context);
            }
            else
                symbol = SFD_SYMBOL(bits, motion);
        }
        else
            symbol = SFD_SYMBOL(bits, motion);
        if(symbol < 0)
            media_mpeg_fail(bits->context, KOSDEC_SFD_MPEG_INVALID);
        bool negative = sfd_bits_take(bits, 1);
        int residual = unit == 1 ? 0 : (int)sfd_bits_take(bits, bits_count);
        int delta = 1 + (symbol - 1) * unit + residual;
        int coord = *coords[axis] + (negative ? -delta : delta);
        const int limit = 16 * unit;
        if(coord < -limit)
            coord += 2 * limit;
        else if(coord >= limit)
            coord -= 2 * limit;
        *coords[axis] = coord;
    }
}

static int sfd_half_floor(int coordinate) {
    return (coordinate - (coordinate < 0 && coordinate % 2 != 0)) / 2;
}

static unsigned sfd_at_edge(int coordinate, unsigned size) {
    if(coordinate < 0)
        return 0;
    return (unsigned)coordinate < size ? (unsigned)coordinate : size - 1;
}

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
/* Only aligned interior rows reach these four-pixel loads and stores. */
static inline uint32_t sfd_word(const uint8_t *p) {
    uint32_t x;
    memcpy(&x, __builtin_assume_aligned(p, 4), sizeof(x));
    return x;
}

static inline void sfd_put_word(uint8_t *p, uint32_t x) {
    memcpy(__builtin_assume_aligned(p, 4), &x, sizeof(x));
}

/* The whole reference row begins on a word boundary. Every interior
   window ends within that row, including its optional right neighbor.
   Read the two containing words rather than an unaligned uint32_t. */
static inline uint32_t sfd_shifted_word(const uint8_t *src, unsigned shift) {
    uint32_t a = sfd_word(src);
    return shift ? (a >> shift) | (sfd_word(src + 4) << (32 - shift)) : a;
}

static inline uint32_t sfd_average_word(uint32_t a, uint32_t b) {
    return (a | b) - (((a ^ b) >> 1) & 0x7f7f7f7f);
}

static __attribute__((noinline)) void sfd_shift_copy(const uint8_t *src, uint8_t *dst,
    unsigned width, unsigned size, unsigned shift) {
    for(unsigned y = 0; y < size; ++y) {
        for(unsigned x = 0; x < size; x += 4)
            sfd_put_word(dst + y * width + x, sfd_shifted_word(src + y * width + x, shift));
    }
}

/* Backward prediction must round its own interpolation before it is
   averaged with the forward prediction. Keep that second step separate. */
static inline void sfd_predict_word(uint8_t *out, uint32_t sample, bool blend) {
    sfd_put_word(out, blend ? sfd_average_word(sfd_word(out), sample) : sample);
}

static __attribute__((noinline)) void sfd_horizontal(const uint8_t *src, uint8_t *dst,
    unsigned width, unsigned size, unsigned off, bool blend) {
    unsigned shift = 8 * off;
    for(unsigned y = 0; y < size; ++y) {
        /* The extra half-pixel neighbor guarantees a second containing
           word even at offset zero. Reuse it for the following group. */
        const uint8_t *row = src + y * width;
        uint32_t left = sfd_word(row);
        for(unsigned x = 0; x < size; x += 4) {
            uint32_t right = sfd_word(row + x + 4);
            uint32_t a = shift ? (left >> shift) | (right << (32 - shift)) : left;
            uint32_t b = (a >> 8) | (right << (24 - shift));
            sfd_predict_word(dst + y * width + x, sfd_average_word(a, b), blend);
            left = right;
        }
    }
}

static __attribute__((noinline)) void sfd_vertical(const uint8_t *src, uint8_t *dst,
    unsigned width, unsigned size, unsigned shift, bool blend) {
    for(unsigned x = 0; x < size; x += 4) {
        const uint8_t *p = src + x;
        uint8_t *out = dst + x;
        uint32_t a = sfd_shifted_word(p, shift);
        for(unsigned y = 0; y < size; ++y) {
            p += width;
            uint32_t b = sfd_shifted_word(p, shift);
            sfd_predict_word(out + y * width, sfd_average_word(a, b), blend);
            a = b;
        }
    }
}

/* Carry the unrounded horizontal sums to the next row. Each 16-bit
   lane holds at most 4*255+2, so the lanes cannot affect each other. */
static inline void sfd_pairs(const uint8_t *p, unsigned off, uint32_t *even, uint32_t *odd) {
    uint32_t a = sfd_shifted_word(p, off * 8);
    uint32_t lo = a & 0x00ff00ff, hi = (a >> 8) & 0x00ff00ff;
    *even = lo + hi;
    *odd = hi + ((lo >> 16) | ((uint32_t)p[off + 4] << 16));
}

static __attribute__((noinline)) void sfd_diagonal(const uint8_t *src, uint8_t *dst,
    unsigned width, unsigned size, unsigned off, bool blend) {
    for(unsigned x = 0; x < size; x += 4) {
        const uint8_t *p = src + x;
        uint8_t *out = dst + x;
        uint32_t a, b;
        sfd_pairs(p, off, &a, &b);
        for(unsigned y = 0; y < size; ++y) {
            p += width;
            uint32_t c, d;
            sfd_pairs(p, off, &c, &d);
            uint32_t lo = ((a + c + 0x00020002) >> 2) & 0x00ff00ff;
            uint32_t hi = ((b + d + 0x00020002) << 6) & 0xff00ff00;
            sfd_predict_word(out + y * width, lo | hi, blend);
            a = c;
            b = d;
        }
    }
}

static __attribute__((noinline)) void sfd_blend_rows(const uint8_t *src, uint8_t *dst,
    unsigned width, unsigned size, unsigned shift) {
    for(unsigned y = 0; y < size; ++y) {
        for(unsigned x = 0; x < size; x += 4) {
            uint32_t sample = sfd_shifted_word(src + y * width + x, shift);
            sfd_predict_word(dst + y * width + x, sample, true);
        }
    }
}
#endif

static void sfd_motion_plane(const uint8_t *src, uint8_t *dst,
    unsigned width, unsigned height, unsigned x, unsigned y, unsigned size,
    int mv_x, int mv_y, bool fast, bool blend) {
    const int dx = sfd_half_floor(mv_x), dy = sfd_half_floor(mv_y);
    const bool fraction_x = mv_x != 2 * dx, fraction_y = mv_y != 2 * dy;
    const int left = (int)x + dx, top = (int)y + dy;
    const bool interior = left >= 0 && top >= 0 &&
        (unsigned)left + size + fraction_x <= width &&
        (unsigned)top + size + fraction_y <= height;
    dst += y * width + x;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    if(interior && !(fast && fraction_x && fraction_y) &&
       !(((uintptr_t)src | (uintptr_t)dst | width) & 3)) {
        unsigned off = (unsigned)left & 3;
        const uint8_t *p = src + (unsigned)top * width + ((unsigned)left - off);
        if(fraction_x && fraction_y)
            sfd_diagonal(p, dst, width, size, off, blend);
        else if(fraction_x)
            sfd_horizontal(p, dst, width, size, off, blend);
        else if(fraction_y)
            sfd_vertical(p, dst, width, size, off * 8, blend);
        else if(blend)
            sfd_blend_rows(p, dst, width, size, off * 8);
        else if(off)
            sfd_shift_copy(p, dst, width, size, off * 8);
        if(blend || fraction_x || fraction_y || off)
            return;
    }
#endif
    if(interior && !fraction_x && !fraction_y && !blend) {
        src += (unsigned)top * width + (unsigned)left;
        /* Fixed-size aligned copies inline on SH-4. Integer motion may
           still move a reference off alignment, even within a plane. */
        if(!(((uintptr_t)src | (uintptr_t)dst | width) & 3)) {
            for(unsigned row = 0; row < size; ++row) {
                void *out = __builtin_assume_aligned(dst + row * width, 4);
                const void *in = __builtin_assume_aligned(src + row * width, 4);
                if(size == 16)
                    memcpy(out, in, 16);
                else
                    memcpy(out, in, 8);
            }
        }
        else {
            for(unsigned row = 0; row < size; ++row)
                memcpy(dst + row * width, src + row * width, size);
        }
        return;
    }
    if(interior && !blend) {
        /* Keep border clamping and bidirectional prediction out of
           single-reference half-pixel rows. */
        src += (unsigned)top * width + (unsigned)left;
        for(unsigned row = 0; row < size; ++row) {
            const uint8_t *first = src + row * width;
            uint8_t *out = dst + row * width;
            if(fraction_x && fraction_y && !fast) {
                const uint8_t *second = first + width;
                for(unsigned i = 0; i < size; ++i)
                    out[i] = media_mpeg_average4(first[i], first[i+1], second[i], second[i+1]);
            }
            else {
                const uint8_t *other = first + (fraction_y ? width : 0) + fraction_x;
                for(unsigned i = 0; i < size; ++i)
                    out[i] = media_mpeg_average2(first[i], other[i]);
            }
        }
        return;
    }

    for(unsigned row = 0; row < size; ++row) {
        int sy = top + (int)row;
        unsigned a = interior ? (unsigned)sy : sfd_at_edge(sy, height);
        unsigned b = interior ? a + fraction_y : sfd_at_edge(sy + fraction_y, height);
        const uint8_t *first = src + a * width, *second = src + b * width;
        uint8_t *output = dst + row * width;
        for(unsigned col = 0; col < size; ++col) {
            int sx = left + (int)col;
            unsigned l = interior ? (unsigned)sx : sfd_at_edge(sx, width);
            unsigned r = interior ? l + fraction_x : sfd_at_edge(sx + fraction_x, width);
            unsigned sample = first[l];
            if(fraction_y && fraction_x)
                sample = fast ? media_mpeg_average2(sample, second[r])
                              : media_mpeg_average4(sample, first[r], second[l], second[r]);
            else if(fraction_x)
                sample = media_mpeg_average2(sample, first[r]);
            else if(fraction_y)
                sample = media_mpeg_average2(sample, second[l]);
            output[col] = (uint8_t)(blend ? media_mpeg_average2(output[col], sample) : sample);
        }
    }
}

/* A skipped P macroblock and a coded one with a zero motion vector
   use the same 16x16 luma and two 8x8 chroma rectangles. All three
   planes are consecutive and dimensions are multiples of sixteen. */
static __attribute__((noinline)) void sfd_stationary(const struct sfd_picture *ref,
    struct sfd_picture *target, unsigned width, unsigned column, unsigned row) {
    const unsigned y = (row * width + column) * 16;
    const unsigned uv = row * width * 4 + column * 8;
#ifdef __sh__
    const uint8_t *src = ref->plane[0] + y;
    uint8_t *dst = target->plane[0] + y + 16;
    __asm__ volatile(
        "fschg\n\t"
        ".rept 16\n\t"
        "fmov.d @%[src]+,dr0\n\t" "fmov.d @%[src],dr2\n\t"
        "add %[step],%[src]\n\t"
        "fmov.d dr2,@-%[dst]\n\t" "fmov.d dr0,@-%[dst]\n\t"
        "add %[pitch],%[dst]\n\t"
        ".endr\n\t"
        "fschg"
        : [src] "+&r"(src), [dst] "+&r"(dst)
        : [step] "r"(width - 8), [pitch] "r"(width + 16)
        : "fr0", "fr1", "fr2", "fr3", "memory");
    for(unsigned i = 1; i <= 2; ++i) {
        src = ref->plane[i] + uv;
        dst = target->plane[i] + uv;
        __asm__ volatile(
            "fschg\n\t"
            ".rept 8\n\t"
            "fmov.d @%[src],dr0\n\t" "add %[pitch],%[src]\n\t"
            "fmov.d dr0,@%[dst]\n\t" "add %[pitch],%[dst]\n\t"
            ".endr\n\t"
            "fschg"
            : [src] "+&r"(src), [dst] "+&r"(dst)
            : [pitch] "r"(width / 2)
            : "fr0", "fr1", "memory");
    }
#else
    for(unsigned i = 0; i < 3; ++i) {
        unsigned start = i ? uv : y, size = i ? 8 : 16;
        for(unsigned j = 0; j < size; ++j, start += i ? width / 2 : width)
            memcpy(target->plane[i] + start, ref->plane[i] + start, size);
    }
#endif
}

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
/* Average both zero-motion references directly into the target. Each
   word is read once from each source, with no intermediate target copy. */
static __attribute__((noinline)) void sfd_stationary_pair(const struct sfd_picture *a,
    const struct sfd_picture *b, struct sfd_picture *target, unsigned width,
    unsigned column, unsigned row) {
    for(unsigned i = 0; i < 3; ++i) {
        unsigned size = i ? 8 : 16, pitch = i ? width / 2 : width;
        unsigned start = (row * pitch + column) * size;
        for(unsigned y = 0; y < size; ++y, start += pitch) {
            for(unsigned x = start; x < start + size; x += 4) {
                uint32_t left = sfd_word(a->plane[i] + x);
                uint32_t right = sfd_word(b->plane[i] + x);
                sfd_put_word(target->plane[i] + x, sfd_average_word(left, right));
            }
        }
    }
}
#endif

/* Keep the interpolation loops and edge handling out of the much
   smaller stationary dispatch. GCC otherwise emits two copies of
   the interpolation kernel for different prediction directions. */
#if defined(__sh__) && defined(__GNUC__) && !defined(__clang__)
__attribute__((noclone))
#endif
static __attribute__((noinline)) void sfd_predict_motion(const struct sfd_picture_decoder *dec,
    const struct sfd_picture *source, struct sfd_picture *target, const struct sfd_slice *slice,
    unsigned reference, bool fast, bool blend) {
    const struct sfd_motion *mv = &slice->vector[reference];
    int x = mv->x * (mv->full_pixel ? 2 : 1);
    int y = mv->y * (mv->full_pixel ? 2 : 1);
    for(unsigned plane = 0; plane < 3; ++plane) {
        unsigned div = plane ? 2 : 1;
        unsigned size = 16 / div;
        sfd_motion_plane(source->plane[plane], target->plane[plane],
            dec->width / div, dec->height / div, slice->column * size,
            slice->row * size, size, x / (int)div, y / (int)div, fast, blend);
    }
}

static void sfd_predict(struct context *ctx, const struct sfd_picture_decoder *dec,
    struct sfd_picture *target, const struct sfd_slice *slice, unsigned type) {
    bool forward = type == SFD_P || (slice->direction & SFD_FORWARD);
    bool backward = type == SFD_B && (slice->direction & SFD_BACKWARD);
    int first = type == SFD_P || !forward ? dec->newest : dec->older;
    if(first < 0 || (backward && dec->newest < 0))
        media_mpeg_fail(ctx, KOSDEC_SFD_MPEG_INVALID);
    const struct sfd_picture *ref = &dec->image[first];
    uintptr_t alignment = (uintptr_t)target->plane[0] | (uintptr_t)ref->plane[0];
    if(!forward || !backward) {
        /* A B macroblock using just one reference can copy like a P
           macroblock. The unused vector can still hold a prior value. */
        const struct sfd_motion *mv = &slice->vector[backward];
        if(!mv->x && !mv->y && !(alignment & 7u))
            sfd_stationary(ref, target, dec->width, slice->column, slice->row);
        else
            sfd_predict_motion(dec, ref, target, slice, backward, false, false);
        return;
    }
    const struct sfd_picture *next = &dec->image[dec->newest];
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    if(!(slice->vector[0].x | slice->vector[0].y | slice->vector[1].x | slice->vector[1].y) &&
       !((alignment | (uintptr_t)next->plane[0]) & 3u)) {
        sfd_stationary_pair(ref, next, target, dec->width, slice->column, slice->row);
        return;
    }
#endif
    sfd_predict_motion(dec, ref, target, slice, 0, ctx->controls.fast_halfpel, false);
    sfd_predict_motion(dec, next, target, slice, 1, ctx->controls.fast_halfpel, true);
}

static uint8_t sfd_sample(int value) {
    return (unsigned)value <= 255 ? (uint8_t)value : (uint8_t)~(value >> 31);
}

/* For the default inter matrix (weight 16) the scale is integral.
   All short signed levels are in [-6,6]. Products are below saturation. */
#define SFD_LEVEL(q, n) ((2 * (n) + 1) * (q) - !((q) & 1))
#define SFD_Q(q) [q] = { -SFD_LEVEL(q,6), -SFD_LEVEL(q,5), -SFD_LEVEL(q,4), \
    -SFD_LEVEL(q,3), -SFD_LEVEL(q,2), -SFD_LEVEL(q,1), 0, \
    SFD_LEVEL(q,1), SFD_LEVEL(q,2), SFD_LEVEL(q,3), \
    SFD_LEVEL(q,4), SFD_LEVEL(q,5), SFD_LEVEL(q,6) }
static const float sfd_inter_values[32][13] = {
    SFD_Q(1), SFD_Q(2), SFD_Q(3), SFD_Q(4), SFD_Q(5), SFD_Q(6), SFD_Q(7),
    SFD_Q(8), SFD_Q(9), SFD_Q(10), SFD_Q(11), SFD_Q(12), SFD_Q(13), SFD_Q(14), SFD_Q(15),
    SFD_Q(16), SFD_Q(17), SFD_Q(18), SFD_Q(19), SFD_Q(20), SFD_Q(21), SFD_Q(22), SFD_Q(23),
    SFD_Q(24), SFD_Q(25), SFD_Q(26), SFD_Q(27), SFD_Q(28), SFD_Q(29), SFD_Q(30), SFD_Q(31)
};
#undef SFD_Q
#undef SFD_LEVEL

/* The pattern codebook has seven runs of equal-width prefixes. */
static inline unsigned sfd_pattern_index(unsigned word) {
    if(word >= 0x4000) {
        if(word < 0xa000) return 46 + ((word - 0x4000) >> 11);
        if(word < 0xe000) return 58 + ((word - 0xa000) >> 12);
        return 62;
    }
    if(word >= 0x3000) return 42 + ((word - 0x3000) >> 10);
    if(word >= 0x2000) return 34 + ((word - 0x2000) >> 9);
    if(word >= 0x0400) return 6 + ((word - 0x0400) >> 8);
    return (word - 0x100) >> 7;
}

static inline int sfd_pattern(struct sfd_bits *bits) {
    unsigned word = sfd_peek16(bits);
    if(word < 0x100)
        return -1;
    unsigned field = sfd_pattern_codes[sfd_pattern_index(word)].field;
    unsigned width = 1 + (field >> 12);
    if(width > bits->end - bits->position)
        return -1;
    bits->position += width;
    media_mpeg_tick(bits->context);
    return field & 63;
}

/* Luma and chroma use different short codes. The remaining widths
   follow consecutive runs of leading ones in both codebooks. */
static inline int sfd_dc_width(struct sfd_bits *bits, unsigned plane) {
    unsigned word = sfd_peek16(bits);
    /* The all-ones suffix is unused in both DC codebooks. */
    if(word >= (plane ? 0xff00u : 0xfe00u))
        return -1;
    unsigned index;
    if(word < 0xc000)
        index = (word < 0x8000 || plane) ? word >> 14 : (word >> 13) - 2;
    else
        index = (plane ? 3 : 4) + (word >= 0xe000) + (word >= 0xf000) +
                (word >= 0xf800) + (word >= 0xfc00) + (plane && word >= 0xfe00);
    unsigned field = (plane ? sfd_dc_chroma_codes : sfd_dc_lum_codes)[index].field;
    unsigned width = 1 + (field >> 12);
    if(width > bits->end - bits->position)
        return -1;
    bits->position += width;
    media_mpeg_tick(bits->context);
    return field & 15;
}

/* Add a small DC residual to four byte lanes at once. Inverting the
   input and result turns saturated subtraction into addition. */
static inline uint32_t sfd_delta_word(uint32_t a, uint32_t amount, uint32_t invert) {
    const uint32_t high = 0x80808080u;
    a ^= invert;
    uint32_t sum = (a & ~high) + amount;
    uint32_t carry = a & sum & high;
    return ((sum ^ (a & high)) | carry | (carry - (carry >> 7))) ^ invert;
}

/* For half-integral DC with a +1 mismatch corner, delta is the floor.
   The (7,7) basis has alternating signs and magnitude strictly between
   zero and 1/4, so even squares round up and odd squares round down. */
static inline void sfd_add_dc(uint8_t *dst, unsigned stride, int delta, bool half) {
    if(!delta && !half)
        return;
    if((unsigned)(delta + 127) <= 254u - half && !(((uintptr_t)dst | stride) & 3)) {
        uint32_t amount = (uint32_t)(delta < 0 ? -delta : delta) * 0x01010101u;
        uint32_t invert = delta < 0 ? UINT32_MAX : 0;
        if(half) {
            const uint8_t even[4] = { 1, 0, 1, 0 };
            uint32_t step;
            memcpy(&step, even, 4);
            amount = delta < 0 ? amount - step : amount + step;
        }
        for(unsigned row = 0; row < 8; ++row) {
            uint8_t *out = __builtin_assume_aligned(dst + row * stride, 4);
            uint32_t a, b;
            memcpy(&a, out, 4);
            memcpy(&b, out + 4, 4);
            a = sfd_delta_word(a, amount, invert);
            b = sfd_delta_word(b, amount, invert);
            memcpy(out, &a, 4);
            memcpy(out + 4, &b, 4);
            if(half)
                amount = (amount << 8) | (amount >> 24);
        }
        return;
    }
    for(unsigned row = 0; row < 8; ++row) {
        uint8_t *out = dst + row * stride;
        for(unsigned i = 0; i < 8; ++i)
            out[i] = sfd_sample(out[i] + delta + (half && !((row + i) & 1)));
    }
}

struct sfd_macroblock_work {
    struct sfd_idct_target target[6];
    unsigned count;
};

#include "mpeg2_profile.h"

static __attribute__((noinline)) void sfd_block(struct sfd_slice *slice, uint8_t *dst, unsigned stride,
    unsigned plane, bool intra, struct sfd_macroblock_work *work) {
    struct sfd_bits *b = &slice->bits;
    float *coef = slice->coefficients + 64 * work->count;
#ifdef __sh__
    float *zero = coef + 64;
    __asm__ volatile(
        "fldi0 fr0\n\t"
        "fldi0 fr1\n\t"
        "fschg\n\t"
        ".rept 32\n\t"
        "fmov.d dr0,@-%0\n\t"
        ".endr\n\t"
        "fschg"
        : "+r"(zero) : : "fr0", "fr1", "memory");
#else
    memset(coef, 0, 64 * sizeof(*coef));
#endif
    int16_t *residual = b->context->residual;
    unsigned next = 0;
    if(intra) {
        int width = sfd_dc_width(b, plane);
        if(width < 0)
            media_mpeg_fail(b->context, KOSDEC_SFD_MPEG_TRUNCATED);
        int differential = width ? (int)sfd_bits_take(b, (unsigned)width) : 0;
        if(width && differential < (1 << (width - 1)))
            differential -= (1 << width) - 1;
        if(media_mpeg_dc_coefficient(slice->dc[plane], differential, coef))
            media_mpeg_fail(b->context, KOSDEC_SFD_MPEG_COEFFICIENT);
        slice->dc[plane] = coef[0] * 0.125f;
        next = 1;
    }
    if(slice->mpeg2) {
        next = sfd_mpeg2_coefficients(slice, coef, next, intra);
        goto complete;
    }
    /* At most 64 coefficients plus one terminating or invalid symbol.
       Charge complete run/level pairs together. A normal escape costs
       three ticks. The scalar reader handles tight work budgets, extended
       escapes and tails with fewer than four readable bytes. */
    if(b->context->work_limit - b->context->stats.work >= 65 * 3) {
        size_t pos = b->position;
        unsigned cost = 0;
        const float *values = (!intra && slice->default_inter) ?
            slice->inter_values[slice->scale] + 6 : NULL;
        const float (*levels)[64] = (intra && slice->cached_scale == slice->scale) ?
            slice->intra_values + SFD_INTRA_LEVEL : NULL;
        const uint8_t *weight = intra ? slice->intra_weights : slice->inter_weights;
        /* Only the first inter coefficient uses 1s for signed one.
           After it, 10 ends the block and 11s encodes signed one. */
        if(!next && b->end - pos >= 25) {
            const uint8_t *p = b->bytes + (pos >> 3);
            unsigned pair = ((unsigned)p[0] << 8) + p[1];
            unsigned code = (pair >> (14 - (pos & 7))) & 3;
            if(code >= 2) {
                int level = code == 2 ? 1 : -1;
                coef[0] = values ? values[level] :
                    media_mpeg_dequantize(level, slice->scale, weight[0], false);
                pos += 2;
                cost += 2;
                next = 1;
            }
        }
        while(b->end - pos >= 25) {
            const uint8_t *p = b->bytes + (pos >> 3);
            unsigned pair = ((unsigned)p[0] << 8) + p[1];
            unsigned bits = (pair >> (7 - (pos & 7))) & 511u;
            int level;
            unsigned run;
            if(bits >= 16) {
                unsigned field = slice->signed_coeff[bits];
                /* The zero entries left above prefix 15 are all EOB. */
                if(!field) {
                    b->position = pos + 2;
                    b->context->stats.work += cost + 1;
                    goto complete;
                }
                pos += field >> 12;
                run = (field >> 8) & 15;
                level = (int8_t)field;
            } else {
                unsigned window = ((pair << 16) + ((unsigned)p[2] << 8) + p[3]) << (pos & 7);
                if(bits >= 8) {
                    unsigned escape = (window >> 12) & 255;
                    if(!(escape & 127))
                        break;
                    pos += 20;
                    ++cost;
                    run = (window >> 20) & 63;
                    level = (int8_t)escape;
                } else {
                    unsigned word = window >> 16;
                    if(word < 16)
                        break;
                    unsigned field = sfd_coeff_codes[sfd_long_coeff(word)].field;
                    unsigned len = (field >> 12) + 2;
                    pos += len;
                    run = (field >> 6) & 63;
                    level = field & 63;
                    if((window >> (32 - len)) & 1)
                        level = -level;
                }
            }
            cost += 2;
            next += run;
            if(next >= 64) {
                b->context->stats.work += cost;
                media_mpeg_fail(b->context, KOSDEC_SFD_MPEG_INVALID);
            }
            unsigned index = slice->scan[next++];
            coef[index] = levels && (unsigned)(level + SFD_INTRA_LEVEL) <=
                2 * SFD_INTRA_LEVEL ? levels[level][index] :
                values && (unsigned)(level + 6) <= 12 ? values[level] :
                media_mpeg_dequantize(level, slice->scale, weight[index], intra);
        }
        b->position = pos;
        b->context->stats.work += cost;
    }
    for(;;) {
        unsigned run;
        int level;
        int word;
        if(!next && (sfd_peek16(b) & 0x8000)) {
            (void)sfd_bits_take(b, 1);
            word = 1;
        } else {
            word = SFD_SYMBOL(b, coeff);
        }
        if(word < 0)
            media_mpeg_fail(b->context, KOSDEC_SFD_MPEG_TRUNCATED);
        if(word == 2049)
            break;
        if(word == 2048) {
            run = sfd_bits_take(b, 6);
            unsigned value = sfd_bits_take(b, 8);
            if(value == 0 || value == 128)
                level = (int)sfd_bits_take(b, 8) - (value ? 256 : 0);
            else
                level = (int)value - (value >= 128 ? 256 : 0);
            if(!level)
                media_mpeg_fail(b->context, KOSDEC_SFD_MPEG_INVALID);
        } else {
            run = (unsigned)word >> 6;
            level = word & 63;
            if(sfd_bits_take(b, 1))
                level = -level;
        }
        if(next + run >= 64)
            media_mpeg_fail(b->context, KOSDEC_SFD_MPEG_INVALID);
        unsigned index = slice->scan[next + run];
        coef[index] = media_mpeg_dequantize(level, slice->scale,
            intra ? slice->intra_weights[index] : slice->inter_weights[index], intra);
        next += run + 1;
    }
complete:
    /* DC shortcuts and observers run immediately in decode order. An
       unobserved AC block only reserves a slot once parsing succeeds.
       Its destination never overlaps another block of this macroblock. */
#ifndef MEDIA_MPEG_IDCT_TEST
    if(next > 1 && !b->context->block) {
        struct context *ctx = b->context;
        if(ctx->stats.blocks == ctx->block_limit)
            media_mpeg_fail(ctx, KOSDEC_SFD_MPEG_LIMIT);
        ++ctx->stats.blocks;
        ++ctx->stats.general_blocks;
        /* Only the first AC position could have been coded. Keep
           the ordinary transform for any actual horizontal detail. */
        if(next == 2 && !intra && coef[1] == 0 && coef[63] == 1) {
            int dc = (int)coef[0];
            if((dc & 7) == 4) {
                sfd_add_dc(dst, stride, (dc - 4) / 8, true);
                return;
            }
        }
        work->target[work->count++] = (struct sfd_idct_target){
            .dst = dst, .stride = stride, .low_span = next <= 10 ? next : 0,
            .bias = !plane && ctx->controls.adjust_y16 ? 16 : 0
        };
        return;
    }
#endif
    media_mpeg_transform(b->context, coef, next, residual);
    const int bias = intra && !plane && b->context->controls.adjust_y16 ? 16 : 0;
    if(intra && next == 1) {
        uint32_t pixels = sfd_sample(residual[0] - bias) * UINT32_C(0x01010101);
        if(!(((uintptr_t)dst | stride) & 3)) {
            for(unsigned row = 0; row < 8; ++row) {
                uint8_t *out = __builtin_assume_aligned(dst + row * stride, 4);
                memcpy(out, &pixels, 4);
                memcpy(out + 4, &pixels, 4);
            }
        }
        else {
            for(unsigned row = 0; row < 8; ++row)
                memset(dst + row * stride, (uint8_t)pixels, 8);
        }
        return;
    }
    if(next <= 1) {
        sfd_add_dc(dst, stride, residual[0], false);
        return;
    }
    for(unsigned row = 0; row < 8; ++row) {
        uint8_t *out = dst + row * stride;
        for(unsigned i = 0; i < 8; ++i)
            out[i] = sfd_sample(residual[row * 8 + i] + (intra ? -bias : out[i]));
    }
}

static void sfd_reset_dc(struct sfd_slice *slice) {
    slice->dc[0] = slice->dc[1] = slice->dc[2] = 128;
}

/* Use the first intra scale encountered in this picture. A later scale
   change falls back to normal dequantization until the original scale
   returns. Even a stream changing scale on every macroblock builds at
   most one table per picture. Use the actual sequence weights. */
static __attribute__((noinline)) void sfd_cache_intra(struct context *ctx,
    const uint8_t *weights, unsigned scale) {
    for(int level = -SFD_INTRA_LEVEL; level <= SFD_INTRA_LEVEL; ++level) {
        if(!level) continue;
        for(unsigned i = 0; i < 64; ++i)
            ctx->intra_values[level + SFD_INTRA_LEVEL][i] =
                media_mpeg_dequantize(level, scale, weights[i], true);
    }
    ctx->intra_scale = scale;
}

/* All B modes fit in six bits. Index the existing codebook directly,
   including the rarely used quantized modes. A zero prefix is invalid. */
static inline int sfd_b_mode(struct sfd_bits *bits) {
    static const uint8_t index[64] = {
        0, 0, 1, 2, 3, 3, 4, 4, 5, 5, 5, 5, 6, 6, 6, 6,
        7, 7, 7, 7, 7, 7, 7, 7, 8, 8, 8, 8, 8, 8, 8, 8,
        9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9,
        10,10,10,10,10,10,10,10,10,10,10,10,10,10,10,10
    };
    size_t pos = bits->position;
    if(bits->end - pos < 9)
        return SFD_SYMBOL(bits, b_type);
    const uint8_t *p = bits->bytes + (pos >> 3);
    unsigned prefix = (((unsigned)p[0] << 8) | p[1]) >> (10 - (pos & 7)) & 63;
    if(!prefix)
        return -1;
    unsigned field = sfd_b_type_codes[index[prefix]].field;
    bits->position += 1 + (field >> 12);
    media_mpeg_tick(bits->context);
    return field & 31;
}

static void sfd_macroblock(const struct sfd_picture_decoder *dec, struct sfd_picture *target,
    struct sfd_slice *slice, unsigned type) {
    struct sfd_bits *b = &slice->bits;
    int mode;
    if(type == SFD_B)
        mode = sfd_b_mode(b);
    else if(sfd_take_one(b))
        mode = type == SFD_I ? SFD_INTRA : SFD_FORWARD | SFD_PATTERN;
    else
        mode = type == SFD_I ? SFD_SYMBOL(b, i_type) : SFD_SYMBOL(b, p_type);
    if(mode < 0)
        media_mpeg_fail(b->context, KOSDEC_SFD_MPEG_INVALID);
    if(mode & SFD_QUANT)
        slice->scale = sfd_bits_take(b, 5);
    if(!slice->scale)
        media_mpeg_fail(b->context, KOSDEC_SFD_MPEG_INVALID);
    bool intra = (mode & SFD_INTRA) != 0;
    slice->direction = (unsigned)mode & (SFD_FORWARD | SFD_BACKWARD);
    if(intra) {
        if(!slice->mpeg2 && !b->context->intra_scale)
            sfd_cache_intra(b->context, slice->intra_weights, slice->scale);
        slice->cached_scale = b->context->intra_scale;
        slice->vector[0].x = slice->vector[0].y = 0;
        slice->vector[1].x = slice->vector[1].y = 0;
    } else {
        sfd_reset_dc(slice);
        if(mode & SFD_FORWARD)
            sfd_read_vector(b, &slice->vector[0]);
        else if(type == SFD_P)
            slice->vector[0].x = slice->vector[0].y = 0;
        if(mode & SFD_BACKWARD)
            sfd_read_vector(b, &slice->vector[1]);
        sfd_predict(b->context, dec, target, slice, type);
    }
    if(!(mode & (SFD_INTRA | SFD_PATTERN)))
        return;
    int mask = intra ? 63 : sfd_pattern(b);
    if(mask < 0)
        media_mpeg_fail(b->context, KOSDEC_SFD_MPEG_INVALID);
    struct sfd_macroblock_work work;
    work.count = 0;
    for(unsigned block = 0; block < 6; ++block) {
        if(!(mask & (32 >> block)))
            continue;
        unsigned plane = block < 4 ? 0 : block - 3;
        unsigned size = plane ? 8 : 16, stride = plane ? dec->width / 2 : dec->width;
        unsigned x = slice->column * size, y = slice->row * size;
        if(!plane) {
            x += (block & 1) * 8;
            y += (block >> 1) * 8;
        }
        sfd_block(slice, target->plane[plane] + y * stride + x, stride, plane, intra, &work);
    }
    if(work.count)
        kosdec_sfd_private_idct_render(slice->coefficients, work.target,
            work.count, intra, b->context->scratch);
}

static bool sfd_zero_pad(struct sfd_bits *bits) {
    while(bits->position != bits->end) {
        size_t remaining = bits->end - bits->position;
        unsigned take = remaining > 16 ? 16 : (unsigned)remaining;
        if(sfd_bits_take(bits, take))
            return false;
    }
    return true;
}

/* A slice can cover an entire picture. Check between completed macroblocks,
   including long runs of predicted blocks, outside IDCT/FPU state changes. */
static inline void sfd_video_checkpoint(struct context *ctx, unsigned next) {
    if(!(next & 7u) && ctx->checkpoint)
        ctx->checkpoint->run(ctx->checkpoint->context);
}

/* Advance both coded and skipped blocks, including across slice rows.
   Avoid recomputing the address quotient for each plane and block. */
static inline void sfd_next_mb(struct sfd_slice *slice, unsigned columns) {
    if(++slice->column == columns) {
        slice->column = 0;
        ++slice->row;
    }
}

static unsigned sfd_decode_slice(const struct sfd_picture_decoder *dec,
    struct sfd_picture *target, struct sfd_slice *slice,
    unsigned row, unsigned next, unsigned type) {
    unsigned count = dec->columns * dec->rows;
    unsigned origin = row * dec->columns;
    struct sfd_bits *bits = &slice->bits;
    slice->scale = sfd_bits_take(bits, 5);
    while(sfd_bits_take(bits, 1))
        (void)sfd_bits_take(bits, 8);
    sfd_reset_dc(slice);
    unsigned jump = sfd_advance_mb(bits, count - origin);
    if(!jump || origin + jump - 1 != next)
        media_mpeg_fail(bits->context, KOSDEC_SFD_MPEG_TRUNCATED);
    slice->row = next / dec->columns;
    slice->column = next - slice->row * dec->columns;
    for(;;) {
        sfd_macroblock(dec, target, slice, type);
        sfd_next_mb(slice, dec->columns);
        sfd_video_checkpoint(bits->context, ++next);
        if(next == count)
            break;
        /* Increment one is also proof that this is not slice padding. */
        if(sfd_take_one(bits))
            continue;
        if((sfd_peek16(bits) >> 5) == 0)
            break;
        jump = sfd_advance_mb(bits, count - next);
        if(!jump)
            media_mpeg_fail(bits->context, KOSDEC_SFD_MPEG_INVALID);
        if(jump > 1) {
            if(type == SFD_I || (type == SFD_B && !slice->direction))
                media_mpeg_fail(bits->context, KOSDEC_SFD_MPEG_INVALID);
            sfd_reset_dc(slice);
            if(type == SFD_P)
                slice->vector[0].x = slice->vector[0].y = 0;
            for(; jump > 1; --jump) {
                sfd_predict(bits->context, dec, target, slice, type);
                sfd_next_mb(slice, dec->columns);
                sfd_video_checkpoint(bits->context, ++next);
            }
        }
    }
    if(!sfd_zero_pad(bits))
        media_mpeg_fail(bits->context, KOSDEC_SFD_MPEG_INVALID);
    return next;
}

static bool sfd_zero_direction(struct sfd_bits *b) {
    int mode = sfd_b_mode(b);
    return (mode == SFD_FORWARD || mode == SFD_BACKWARD) &&
        SFD_SYMBOL(b, motion) == 0 && SFD_SYMBOL(b, motion) == 0;
}

/* Strict prefix classifier, not a substitute for the regular slice parser. */
static bool sfd_empty_b(struct sfd_bits bits, unsigned span) {
    if(span < 2 || bits.end < 8)
        return false;
    if((sfd_bits_take(&bits, 7) & 3) != 1 || !sfd_zero_direction(&bits))
        return false;
    return sfd_advance_mb(&bits, span) == span - 1 && sfd_zero_direction(&bits);
}

/* Find the 01 of a 00 00 01 prefix, or return limit. The caller has
   two preceding bytes. Never load a word across the supplied boundary. */
static inline size_t sfd_prefix_tail(const uint8_t *data, size_t first, size_t limit) {
    const uint8_t *p = data + first, *end = data + limit;
    while(p < end) {
#ifdef __sh__
        if(!((uintptr_t)p & 3) && end - p >= 4) {
            uint32_t word;
            memcpy(&word, __builtin_assume_aligned(p, 4), 4);
            int hit;
            __asm__("cmp/str %1,%2\n\tmovt %0"
                    : "=r"(hit) : "r"(word), "r"(UINT32_C(0x01010101)) : "t");
            if(!hit) {
                p += 4;
                continue;
            }
        }
        if(*p == 1 && !p[-1] && !p[-2])
            return p - data;
#else
        p = memchr(p, 1, (size_t)(end - p));
        if(!p)
            break;
        if(!p[-1] && !p[-2])
            return p - data;
#endif
        ++p;
    }
    return limit;
}

static size_t sfd_start(struct context *ctx, const struct sfd_coded_buffer *b, size_t pos) {
    if(pos >= b->length || b->length - pos < 4)
        return b->length;
    /* Bound the search and charge exactly one tick per candidate offset. */
    size_t first = pos + 2, limit = b->length - 1;
    size_t remaining = ctx->work_limit - ctx->stats.work;
    bool bounded = limit - first > remaining;
    if(bounded)
        limit = first + remaining;
    size_t tail = sfd_prefix_tail(b->data, first, limit);
    bool found = tail != limit;
    ctx->stats.work += tail - first + found;
    if(!found && bounded)
        media_mpeg_fail(ctx, KOSDEC_SFD_MPEG_LIMIT);
    return found ? tail - 2 : b->length;
}

static bool sfd_slice_code(unsigned value) {
    return value >= 1 && value <= 0xaf;
}

static struct sfd_bits sfd_payload(struct context *ctx, const struct sfd_coded_buffer *buffer,
    size_t start, size_t end) {
    return (struct sfd_bits){ctx, buffer->data + start, 0, (end - start) * 8};
}

static struct sfd_picture *sfd_decode_picture(struct context *ctx, struct sfd_picture_decoder *dec,
    const struct sfd_coded_buffer *b, size_t start, size_t first_slice, size_t end) {
    struct sfd_bits header = sfd_payload(ctx, b, start + 4, first_slice);
    (void)sfd_bits_take(&header, 10); /* temporal_reference, already indexed by admission */
    unsigned type = sfd_bits_take(&header, 3);
    (void)sfd_bits_take(&header, 16); /* vbv_delay */
    if(type < SFD_I || type > SFD_B)
        media_mpeg_fail(ctx, KOSDEC_SFD_MPEG_INVALID);
    struct sfd_motion config[2] = {{0}};
    for(unsigned i = 0; i < type - 1; ++i) {
        config[i].full_pixel = sfd_bits_take(&header, 1);
        unsigned f_code = sfd_bits_take(&header, 3);
        if(!f_code)
            media_mpeg_fail(ctx, KOSDEC_SFD_MPEG_INVALID);
        config[i].vertical_bits = config[i].residual_bits = f_code - 1;
    }
    while(sfd_bits_take(&header, 1))
        (void)sfd_bits_take(&header, 8);

    if(dec->mpeg2)
        sfd_mpeg2_picture(&header, type, config);
    size_t next_slice = sfd_start(ctx, b, first_slice + 4);
    struct kosdec_sfd_mpeg_timing timing = picture_timing(ctx);
    /* On the managed I/P/B clock shed only disposable pictures.
       Explicit caller cutoffs keep the normal recovery contract. */
    bool protect = dec->mpeg2_b && type != SFD_B && ctx->forecast_references &&
                   ctx->recovery == SFD_REFS_VALID;
    if((type == SFD_B && ((ctx->skip_before_enabled && picture_before(ctx, ctx->skip_before_pts)) ||
         (ctx->skip_empty_b && b->data[first_slice + 3] == 1 &&
          sfd_empty_b(sfd_payload(ctx, b, first_slice + 4, next_slice), dec->columns * dec->rows)))) ||
       (!protect && adaptive_skip(ctx, type == SFD_I, type == SFD_B, &timing))) {
        ++ctx->skipped_pictures;
        return NULL;
    }
    /* Recovery can leave only the new intra reference. A backward-only
       leading B may use it; sfd_predict checks each requested reference. */
    if(type == SFD_P && dec->newest < 0)
        media_mpeg_fail(ctx, KOSDEC_SFD_MPEG_INVALID);

    int slot = 0;
    while(slot == dec->older || slot == dec->newest)
        ++slot;
    struct sfd_picture *image = &dec->image[slot];
    /* Word-aligned workspaces need up to one extra float before the
       aligned SH-4 clear. Choose the scratch address once per picture. */
    float *coef = ctx->coefficients + (((uintptr_t)ctx->coefficients >> 2) & 1);
    ctx->intra_scale = 0; /* No table built for this picture yet. */
    unsigned next = 0;
    for(size_t pos = first_slice; pos < end;) {
        unsigned row = b->data[pos + 3] - 1;
        if(row >= dec->rows)
            media_mpeg_fail(ctx, KOSDEC_SFD_MPEG_INVALID);
        struct sfd_slice slice = {
            .bits = sfd_payload(ctx, b, pos + 4, next_slice),
            .coefficients = coef, .scan = ctx->scan, .signed_coeff = ctx->signed_coeff,
            .inter_values = ctx->inter_values, .intra_values = ctx->intra_values,
            .vector = {config[0], config[1]},
            .intra_weights = dec->intra_weights,
            .default_inter = dec->default_inter, .mpeg2 = dec->mpeg2,
            .inter_weights = dec->inter_weights
        };
        next = sfd_decode_slice(dec, image, &slice, row, next, type);
        pos = next_slice;
        if(pos < end)
            next_slice = sfd_start(ctx, b, pos + 4);
    }
    if(next != dec->columns * dec->rows)
        media_mpeg_fail(ctx, KOSDEC_SFD_MPEG_TRUNCATED);

    image->timing = timing;
    if(type != SFD_B)
        decoded_reference(ctx);
    ctx->timed_skip_streak = 0;
    ++ctx->decoded_pictures;
    if(type == SFD_B)
        return image;
    /* The previous forward reference cannot be used by any later B.
       If still queued, leave it with the presenter and take its spare. */
    if(dec->held) {
        if(dec->held->pixels) {
            sfd_set_planes(dec->image[dec->older].plane, dec->held->spare,
                           dec->width * dec->height);
            dec->held->pixels = NULL;
        }
        dec->held = NULL;
    }
    dec->older = dec->newest;
    dec->newest = slot;
    return dec->older >= 0 ? &dec->image[dec->older] : NULL;
}

static bool sfd_read_weights(struct sfd_bits *bits, uint8_t *weights) {
    if(!sfd_bits_take(bits, 1))
        return false;
    for(size_t i = 0; i < 64; ++i) {
        unsigned weight = sfd_bits_take(bits, 8);
        if(!weight)
            media_mpeg_fail(bits->context, KOSDEC_SFD_MPEG_INVALID);
        weights[sfd_scan_order[i]] = (uint8_t)weight;
    }
    return true;
}

static struct sfd_picture *sfd_picture_next(struct context *ctx, struct sfd_picture_decoder *dec,
    struct sfd_coded_buffer *b) {
    while(b->consumed < b->length) {
        size_t pos = sfd_start(ctx, b, b->consumed);
        if(pos == b->length)
            break;
        unsigned code = b->data[pos + 3];
        if(code == 0xb3) {
            if(b->length - pos < 12)
                break;
            const uint8_t *header = b->data + pos + 4;
            size_t available = b->length - pos - 4;
            unsigned header_bytes = sfd_mpeg_sequence_bytes(header,
                available < SFD_MPEG_SEQUENCE_MAX_BYTES ? (unsigned)available :
                    SFD_MPEG_SEQUENCE_MAX_BYTES);
            if(available < header_bytes)
                break;
            b->consumed = pos + 4 + header_bytes;
            if(dec->mpeg2) {
                if(b->length - b->consumed < 10) {
                    b->consumed = pos;
                    break;
                }
                sfd_mpeg2_sequence(ctx, b->data + b->consumed);
                b->consumed += 10;
            }
            if(dec->width)
                continue;
            struct sfd_bits sequence = sfd_payload(ctx, b, pos + 4, b->consumed);
            sequence.position = 62;
            memcpy(dec->intra_weights, sfd_intra_weights, sizeof(dec->intra_weights));
            memset(dec->inter_weights, 16, sizeof(dec->inter_weights));
            sfd_read_weights(&sequence, dec->intra_weights);
            dec->default_inter = !sfd_read_weights(&sequence, dec->inter_weights);
            dec->width = header[0] * 16u + (header[1] >> 4);
            dec->height = (header[1] & 15u) * 256u + header[2];
            if(!dec->width || !dec->height || ((dec->width | dec->height) & 15u))
                media_mpeg_fail(ctx, KOSDEC_SFD_MPEG_INVALID);
            dec->columns = dec->width / 16;
            dec->rows = dec->height / 16;
            dec->newest = dec->older = -1;
            size_t luma = (size_t)dec->width * dec->height;
            uint8_t *images = arena_alloc(ctx, 3 * (luma + luma / 2));
            for(unsigned i = 0; i < 3; ++i) {
                dec->image[i].plane[0] = images;
                dec->image[i].plane[1] = images + luma;
                dec->image[i].plane[2] = images + luma + luma / 4;
                images += luma + luma / 2;
            }
            continue;
        }
        if(code == 0xb8) {
            if(b->length - pos < 8)
                break;
            b->consumed = pos + 8;
            continue;
        }
        if(code == 0xb7) {
            if(b->sealed)
                b->consumed = b->length;
            break;
        }
        if(dec->mpeg2 && code == 0xb5) {
            /* Optional sequence display metadata, including colour tags.
               Pixel storage and presentation geometry use the coded size. */
            if(b->length - pos < 5)
                break;
            const uint8_t *ext = b->data + pos + 4;
            if(!dec->width || (ext[0] >> 4) != 2)
                media_mpeg_fail(ctx, KOSDEC_SFD_MPEG_INVALID);
            size_t bytes = (ext[0] & 1) ? 12 : 9;
            if(b->length - pos < bytes)
                break;
            if(!(b->data[pos + bytes - 3] & 2))
                media_mpeg_fail(ctx, KOSDEC_SFD_MPEG_INVALID);
            b->consumed = pos + bytes;
            continue;
        }
        if(code != 0) {
            b->consumed = pos + 4;
            continue;
        }
        if(!dec->width)
            media_mpeg_fail(ctx, KOSDEC_SFD_MPEG_INVALID);
        size_t first = sfd_start(ctx, b, pos + 4);
        if(dec->mpeg2 && first < b->length && b->data[first + 3] == 0xb5)
            first = sfd_start(ctx, b, first + 4);
        while(first < b->length && b->data[first + 3] == 0xb2)
            first = sfd_start(ctx, b, first + 4);
        if(first == b->length)
            break;
        if(!sfd_slice_code(b->data[first + 3]))
            media_mpeg_fail(ctx, KOSDEC_SFD_MPEG_TRUNCATED);
        size_t end = first;
        do {
            end = sfd_start(ctx, b, end + 4);
        } while(end < b->length && sfd_slice_code(b->data[end + 3]));
        if(end == b->length)
            break;
        struct sfd_picture *frame = sfd_decode_picture(ctx, dec, b, pos, first, end);
        b->consumed = end;
        if(frame)
            return frame;
    }
    if(b->sealed && dec->width && dec->newest >= 0 && b->consumed == b->length) {
        int last = dec->newest;
        dec->newest = -1;
        return &dec->image[last];
    }
    return NULL;
}

#undef SFD_SYMBOL
#endif

/* Direct-color VQ fitting shared by the host and the optional SH-4 encoder.
 * Train against the colors the PVR can actually store. */
#include "vq_internal.h"
#include <errno.h>
#include <float.h>
#include <stdlib.h>
#include <string.h>
#ifdef __sh__
#include <sh4zam/shz_scalar.h>
#define fit_sqrt shz_sqrtf
#else
#include <math.h>
#define fit_sqrt sqrtf
#endif

typedef struct {
    float feature[16];
    uint32_t sum[16], hits;
    float worst;
    size_t farthest;
    uint8_t packed[8], color[16];
} center_t;

void vq_training_init(vq_training_t *t) {
    if (t)
        *t = (vq_training_t){.iterations = 5, .convergence_percent = .1f,
            .color_weights = {1,1,1}, .frequency_weights = {1,1,1,1}};
}

/* Four orthonormal spatial bands. Input texels are TL, BL, TR, BR.
 * Gains apply before squaring. Neutral RGB gains preserve Euclidean SSE. */
static void transform(const uint8_t *src, const vq_training_t *t,
                      unsigned channels, float *out) {
    float p[4][4];
    for (unsigned i = 0; i < 4; ++i, src += 4) {
        float r = src[0], g = src[1], b = src[2];
        if (t->space == VQ_SPACE_YIQ) {
            p[i][0] = .299f*r + .587f*g + .114f*b;
            p[i][1] = .596f*r - .274f*g - .322f*b;
            p[i][2] = .211f*r - .523f*g + .312f*b;
        } else {
            p[i][0] = r;
            p[i][1] = g;
            p[i][2] = b;
        }
        p[i][3] = src[3];
    }
    for (unsigned c = 0; c < channels; ++c) {
        float gain = c == 3 ? .5f : .5f * t->color_weights[c];
        float a = p[0][c] + p[1][c], b = p[2][c] + p[3][c];
        float u = p[0][c] - p[1][c], v = p[2][c] - p[3][c];
        out[4*c]   = (a+b) * gain * t->frequency_weights[0];
        out[4*c+1] = (a-b) * gain * t->frequency_weights[1];
        out[4*c+2] = (u+v) * gain * t->frequency_weights[2];
        out[4*c+3] = (u-v) * gain * t->frequency_weights[3];
    }
}

static float distance(const float *x, const float *y, unsigned channels, float limit) {
    float error = 0;
    for (unsigned c = 0; c < channels; ++c, x += 4, y += 4) {
        float a = x[0]-y[0], b = x[1]-y[1], u = x[2]-y[2], v = x[3]-y[3];
#ifdef __sh__
        error += shz_mag_sqr4f(a, b, u, v);
        /* Each remaining channel contributes nonnegative error.
           A tie keeps the earlier entry. */
        if (error >= limit)
            break;
#else
        /* The host benefits from a branchless inner loop. */
        (void)limit;
        error += a*a + b*b + u*u + v*v;
#endif
    }
    return error;
}

static void pack(center_t *center, const uint8_t *src, vq_format_t format) {
    static const unsigned bits[][4] = {
        [VQ_ARGB1555] = {5,5,5,1}, [VQ_RGB565] = {5,6,5,0}, [VQ_ARGB4444] = {4,4,4,4}
    };
    for (unsigned i = 0; i < 4; ++i) {
        unsigned word = 0;
        /* Store high to low A,R,G,B; the output bytes are little endian. */
        for (unsigned j = 0; j < 4; ++j) {
            unsigned c = (j+3) % 4, n = bits[format][c], at = 4*i+c;
            unsigned q = (src[at] * ((1u << n)-1) + 127) / 255;
            word = (word << n) | q;
            center->color[at] = !n ? 255 : n == 1 ? q*255 :
                (q << (8-n)) | (q >> (2*n-8));
        }
        center->packed[2*i] = (uint8_t)word;
        center->packed[2*i+1] = (uint8_t)(word >> 8);
    }
}

/* Split the worst represented clusters without allocating a per-block
 * error array. Use each donor once per pass and skip duplicate packed seeds. */
static bool refill(center_t *centers, unsigned active, const uint8_t *pixels,
                   vq_format_t format) {
    bool changed = false;
    for (unsigned i = 0; i < active; ++i) {
        if (centers[i].hits)
            continue;
        for (;;) {
            center_t *donor = NULL;
            for (unsigned j = 0; j < active; ++j) {
                center_t *c = &centers[j];
                if (c->hits > 1 && c->worst > 0 && (!donor || c->worst > donor->worst))
                    donor = c;
            }
            if (!donor)
                return changed;
            donor->worst = 0;
            center_t seed;
            pack(&seed, pixels + 16*donor->farthest, format);
            unsigned j;
            for (j = 0; j < active; ++j)
                if ((j < i || centers[j].hits) && !memcmp(seed.packed, centers[j].packed, 8))
                    break;
            if (j == active) {
                memcpy(centers[i].packed, seed.packed, sizeof(seed.packed));
                memcpy(centers[i].color, seed.color, sizeof(seed.color));
                changed = true;
                break;
            }
        }
    }
    return changed;
}

static bool valid_training(const vq_training_t *t) {
    if (!t->iterations || t->iterations > 256 || (unsigned)t->space > VQ_SPACE_YIQ ||
        !(t->convergence_percent >= 0 && t->convergence_percent <= 100))
        return false;
    for (unsigned i = 0; i < 3; ++i)
        if (!(t->color_weights[i] >= 1e-4f && t->color_weights[i] <= 1024))
            return false;
    for (unsigned i = 0; i < 4; ++i)
        if (!(t->frequency_weights[i] >= 1e-4f && t->frequency_weights[i] <= 1024))
            return false;
    return true;
}

int vq_fit_blocks(const uint8_t *pixels, size_t n, vq_format_t format,
                  const vq_training_t *training, unsigned entries, unsigned base,
                  uint8_t *book, uint8_t *indices, vq_fit_stats_t *stats,
                  double *decoded_rms, bool mipmapped) {
    /* One index per 2x2 block through 2x2, plus the 1x1 mip tail. */
    const size_t max_blocks = (1024u*1024u - 1)/3 + 1;
    if (!n || n > max_blocks || !entries || entries > 256 || base > 256-entries ||
        (unsigned)format > VQ_ARGB4444 || !valid_training(training))
        return -EINVAL;
    unsigned channels = format == VQ_RGB565 ? 3 : 4;
    center_t *centers = calloc(entries, sizeof(*centers));
    uint8_t *labels = malloc(n);
    if (!centers || !labels) {
        free(centers);
        free(labels);
        return -ENOMEM;
    }

    /* Seed across the entire texture before revisiting nearby blocks.
     * Skip duplicate packed seeds, including colors lost to quantization. */
    unsigned active = 0;
    size_t step = (n+entries-1)/entries;
    for (size_t offset = 0; offset < step && active < entries; ++offset) {
        for (size_t i = offset; i < n && active < entries; i += step) {
            center_t *candidate = &centers[active];
            pack(candidate, pixels + i*16, format);
            unsigned j = 0;
            while (j < active && memcmp(centers[j].packed, candidate->packed, 8))
                ++j;
            if (j == active)
                ++active;
        }
    }

    memset(book, 0, entries*8);
    *stats = (vq_fit_stats_t){0};
    for (unsigned pass = 0; ; ++pass) {
        for (unsigned j = 0; j < active; ++j) {
            center_t *c = &centers[j];
            transform(c->color, training, channels, c->feature);
            memset(c->sum, 0, sizeof(c->sum));
            c->hits = 0;
            c->worst = 0;
        }
        float error = 0, correction = 0;
        uint64_t sse = 0;
        for (size_t i = 0; i < n; ++i) {
            const uint8_t *src = pixels + 16*i;
            float point[16];
            transform(src, training, channels, point);
            unsigned closest = 0;
            float best = distance(point, centers[0].feature, channels, FLT_MAX);
            for (unsigned j = 1; j < active && best; ++j) {
                float d = distance(point, centers[j].feature, channels, best);
                if (d < best) {
                    best = d;
                    closest = j;
                }
            }
            center_t *c = &centers[closest];
            ++c->hits;
            if (best > c->worst) {
                c->worst = best;
                c->farthest = i;
            }
            labels[i] = (uint8_t)(base+closest);
            for (unsigned k = 0; k < 16; ++k)
                c->sum[k] += src[k];
            /* Compensated accumulation keeps small improvements observable. */
            float add = best-correction, next = error+add;
            correction = (next-error)-add;
            error = next;
            if (decoded_rms) {
                for (unsigned t = mipmapped && !i ? 3 : 0; t < 4; ++t)
                    for (unsigned k = 0; k < channels; ++k) {
                        int d = src[t*4+k] - c->color[t*4+k];
                        sse += d*d;
                    }
            }
        }

        /* Rounding a centroid can increase the weighted objective. Keep the
         * preceding book and its matching assignments in that case. */
        float rms = fit_sqrt(error / (float)(n*4*channels));
        float previous = stats->weighted_rms;
        if (pass && rms > previous)
            break;
        stats->weighted_rms = rms;
        stats->used_entries = 0;
        if (decoded_rms)
            *decoded_rms = fit_sqrt((float)sse / (float)((4*n - (mipmapped ? 3 : 0))*channels));
        memcpy(indices, labels, n);
        for (unsigned j = 0; j < active; ++j) {
            memcpy(book + 8*j, centers[j].packed, 8);
            stats->used_entries += centers[j].hits != 0;
        }
        if (!error || pass == training->iterations ||
            (pass && training->convergence_percent > 0 &&
             (previous-rms)*100 <= previous*training->convergence_percent))
            break;

        bool changed = false;
        for (unsigned j = 0; j < active; ++j) {
            center_t *c = &centers[j];
            if (!c->hits)
                continue;
            uint8_t mean[16];
            for (unsigned k = 0; k < 16; ++k)
                mean[k] = (c->sum[k] + c->hits/2) / c->hits;
            pack(c, mean, format);
            changed |= memcmp(book + 8*j, c->packed, 8) != 0;
        }
        if (stats->used_entries < active)
            changed |= refill(centers, active, pixels, format);
        ++stats->iterations;
        if (!changed)
            break;
    }
    free(labels);
    free(centers);
    return 0;
}

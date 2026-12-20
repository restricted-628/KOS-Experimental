#ifndef KOS_LIBVQ_INTERNAL_H
#define KOS_LIBVQ_INTERNAL_H
#include "vq_encode.h"

static inline bool valid_rows(const void *pixels, size_t bytes, size_t *stride,
                       unsigned width, unsigned height, size_t channels) {
    if (!pixels || !width || width > 1024 || !height || height > 1024)
        return false;
    size_t row = width * channels;
    if (!*stride)
        *stride = row;
    return *stride >= row && bytes >= row &&
        (height == 1 || *stride <= (bytes - row) / (height - 1));
}

typedef struct {
    const uint8_t *pixels, *alpha;
    size_t stride, alpha_stride;
    unsigned channels;
    bool bgr, invert, opaque;
} vq_view_t;

static inline bool vq_view_init(vq_view_t *v, const vq_image_t *img,
                                const vq_encode_options_t *o, bool separate) {
    bool packed = (unsigned)o->input < VQ_RGB8;
    if (!!img->alpha != separate || (separate && (packed || o->groups)) ||
        (!separate && (img->alpha_bytes || img->alpha_stride)) ||
        (o->invert_alpha && !packed && !separate))
        return false;
    *v = (vq_view_t){.pixels = img->rgba, .stride = img->stride,
        .alpha = img->alpha, .alpha_stride = img->alpha_stride,
        .channels = packed ? 4 : 3,
        .bgr = o->input == VQ_BGRA8 || o->input == VQ_BGR8,
        .invert = o->invert_alpha, .opaque = o->groups || (!separate && !packed)};
    return valid_rows(v->pixels, img->bytes, &v->stride,
                      img->width, img->height, v->channels) &&
           (!separate || valid_rows(v->alpha, img->alpha_bytes, &v->alpha_stride,
                                    img->width, img->height, 1));
}

static inline void vq_read_pixel(const vq_view_t *v, unsigned x, unsigned y,
                                 uint8_t *out) {
    const uint8_t *p = v->pixels + y * v->stride + x * v->channels;
    out[0] = p[v->bgr ? 2 : 0];
    out[1] = p[1];
    out[2] = p[v->bgr ? 0 : 2];
    if (v->opaque)
        out[3] = 255;
    else {
        unsigned a = v->alpha ? v->alpha[y * v->alpha_stride + x] : p[3];
        out[3] = v->invert ? 255 - a : a;
    }
}

/* Input is a chain of 2x2 RGBA8 blocks in hardware order. */
int vq_fit_blocks(const uint8_t *pixels, size_t blocks, vq_format_t format,
                  const vq_training_t *training, unsigned entries, unsigned base,
                  uint8_t *book, uint8_t *indices, vq_fit_stats_t *stats,
                  double *decoded_rms, bool mipmapped);
#endif

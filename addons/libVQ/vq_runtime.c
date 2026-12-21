/* CPU-only Dreamcast texture preparation. No renderer or driver state. */
#include "vq_internal.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#ifdef __sh__
#include <malloc.h>
#endif

void vq_encode_options_init(vq_encode_options_t *options) {
    if (options)
        *options = (vq_encode_options_t){.format = VQ_AUTO,
            .rgb_gamma = 1, .alpha_gamma = 1, .mip_shift = true};
}

void vq_texture_free(vq_texture_t *texture) {
    if (texture) {
        free(texture->data);
        free(texture->palette_rgba);
        *texture = (vq_texture_t){0};
    }
}

/* Square Morton tiles laid consecutively along the longer dimension. */
static unsigned address(unsigned x, unsigned y, unsigned w, unsigned h) {
    unsigned index = 0, bit = 0;
    for (; w > 1 || h > 1; w >>= 1, h >>= 1) {
        if (h > 1) {
            index |= (y & 1) << bit++;
            y >>= 1;
        }
        if (w > 1) {
            index |= (x & 1) << bit++;
            x >>= 1;
        }
    }
    return index;
}

static bool dimension(unsigned n) {
    return n >= 8 && n <= 1024 && !(n & (n-1));
}

int vq_encode_runtime(const vq_image_t *images, size_t levels,
                      const vq_encode_options_t *o, vq_texture_t *output) {
    if (!o || !images || !levels || !output || (unsigned)o->input > VQ_BGR8 ||
        !o->entries || o->entries > 256 || !dimension(images->width) ||
        !dimension(images->height))
        return -EINVAL;
    if ((unsigned)o->format > VQ_ARGB4444 || o->groups || o->metric || o->strided ||
        o->edge || o->width || o->height || o->flip_v || o->alternate_trainer ||
        o->legacy_training || o->legacy_vector_quantization || o->locality_order ||
        o->perfect_mips || o->high_weight_mips || o->dither || o->texconv_normals ||
        o->palette_entries || o->palette_rgba || o->rgb_gamma != 1 || o->alpha_gamma != 1 ||
        (o->mips != VQ_MIP_NONE && o->mips != VQ_MIP_LEGACY && o->mips != VQ_MIP_SUPPLIED))
        return -ENOTSUP;

    unsigned w = images->width, h = images->height;
    unsigned count = 1;
    size_t texels = w*h;
    if (o->mips) {
        if (w != h)
            return -EINVAL;
        for (unsigned size = w/2; size; size >>= 1) {
            texels += size == 1 ? 4 : size*size;
            ++count;
        }
    }
    if (levels != (o->mips == VQ_MIP_SUPPLIED ? count : 1))
        return -EINVAL;
    vq_view_t views[11];
    for (unsigned i = 0; i < levels; ++i)
        if (images[i].width != w >> i || images[i].height != h >> i ||
            !vq_view_init(&views[i], images+i, o, images->alpha != NULL))
            return -EINVAL;

    vq_training_t defaults;
    vq_training_init(&defaults);
    size_t book = o->compact ? o->entries*8 : 2048;
    unsigned base = o->compact ? 256-o->entries : 0;
    size_t length = book + texels/4;
    uint8_t *pixels = malloc(texels*4);
#ifdef __sh__
    uint8_t *data = memalign(32, length);
#else
    uint8_t *data = malloc(length);
#endif
    if (!pixels || !data) {
        free(pixels);
        free(data);
        return -ENOMEM;
    }

    /* Start with the largest map at the end. Each group of four consecutive
     * Morton texels averages to the corresponding texel of the next map. */
    size_t offset = texels;
    for (unsigned l = 0; l < count; ++l, w >>= 1, h >>= 1) {
        offset -= w == 1 ? 4 : w*h;
        uint8_t *dst = pixels + 4*offset;
        if (l < levels) {
            for (unsigned y = 0; y < h; ++y)
                for (unsigned x = 0; x < w; ++x)
                    vq_read_pixel(&views[l], x, y, dst + 4*address(x,y,w,h));
        } else {
            const uint8_t *prev = dst + 4*(w == 1 ? 4 : w*h);
            for (unsigned i = 0; i < w*h; ++i, prev += 16)
                for (unsigned c = 0; c < 4; ++c)
                    dst[4*i+c] = (prev[c]+prev[c+4]+prev[c+8]+prev[c+12]+2)/4;
        }
        if (w == 1)
            for (unsigned i = 1; i < 4; ++i)
                memcpy(dst + i*4, dst, 4);
    }

    vq_texture_t result = {.data = data, .bytes = length, .codebook_bytes = book,
        .width = images->width, .height = images->height, .levels = count,
        .entries = o->entries, .index_base = base, .format = o->format};
    memset(data, 0, book);
    int rc = vq_fit_blocks(pixels, texels/4, o->format, o->training ? o->training : &defaults,
                           o->entries, base, data, data+book, &result.fit,
                           o->measure_rms ? &result.rms : NULL, count > 1);
    free(pixels);
    if (rc) {
        free(data);
        return rc;
    }
    *output = result;
    return 0;
}

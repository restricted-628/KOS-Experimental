/* Copyright (C) 2026 Joseph Black */
#ifndef KOSDEC_SAN_H
#define KOSDEC_SAN_H
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum kosdec_san_blend {
    KOSDEC_SAN_OPAQUE, KOSDEC_SAN_TRANSLUCENT, KOSDEC_SAN_ADDITIVE,
    KOSDEC_SAN_LUMA = 4, KOSDEC_SAN_ALPHA3, KOSDEC_SAN_ALPHA5, KOSDEC_SAN_ALPHA256
};

/* Read-only view of a resident animation. Keep the original bytes intact
   through the last picture borrow and any outstanding upload. */
struct kosdec_san {
    const uint8_t *pictures;
    uint32_t count, width, height, picture_bytes, color_bytes, mask_bytes;
    enum kosdec_san_blend blend;
};

struct kosdec_san_picture {
    const uint8_t *color; /* 384 bytes per 16x16 YUV420 macroblock */
    const uint8_t *mask;  /* optional preformatted mask bytes */
};

/* Return zero or positive errno, leaving the output untouched on failure.
   No allocation. Header alignment is unrestricted. */
int kosdec_san_open(struct kosdec_san *out, const void *data, size_t bytes);
int kosdec_san_get(const struct kosdec_san *animation, uint32_t ordinal,
                   struct kosdec_san_picture *out);

#ifdef __cplusplus
}
#endif
#endif

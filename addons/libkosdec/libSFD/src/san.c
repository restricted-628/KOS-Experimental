/* Copyright (C) 2026 Joseph Black */
#include <kosdec/san.h>
#include <errno.h>
#include <string.h>

static uint32_t le32(const uint8_t *p) {
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

int kosdec_san_open(struct kosdec_san *out, const void *data, size_t bytes) {
    const uint8_t *p = data;
    if(!out || !p)
        return EINVAL;
    if(bytes < 64 || memcmp(p, "SAN ", 4) || le32(p + 4) != 56 ||
       memcmp(p + 56, "DATA", 4))
        return EBADMSG;
    uint32_t mode = le32(p + 36);
    if(memcmp(p + 8, "YU0M", 4) || (mode & 65535) != 1 ||
       (mode >> 16) == 3 || (mode >> 16) > KOSDEC_SAN_ALPHA256)
        return ENOTSUP;
    struct kosdec_san s = {
        .pictures = p + 64, .count = le32(p + 12),
        .width = le32(p + 16), .height = le32(p + 20),
        .picture_bytes = le32(p + 24), .color_bytes = le32(p + 28),
        .mask_bytes = le32(p + 32), .blend = (enum kosdec_san_blend)(mode >> 16)
    };
    if(!s.width || !s.height || ((s.width | s.height) & 15) ||
       s.width > 1024 || s.height > 1024)
        return ENOTSUP;
    uint32_t payload = le32(p + 60);
    if(!s.count || s.color_bytes != s.width * s.height * 3 / 2 ||
       (uint64_t)s.color_bytes + s.mask_bytes != s.picture_bytes ||
       (uint64_t)s.picture_bytes * s.count != payload || payload != bytes - 64 ||
       (s.blend == KOSDEC_SAN_ALPHA256 && !s.mask_bytes))
        return EBADMSG;
    *out = s;
    return 0;
}

int kosdec_san_get(const struct kosdec_san *s, uint32_t ordinal,
                   struct kosdec_san_picture *out) {
    if(!s || !s->pictures || !out)
        return EINVAL;
    if(ordinal >= s->count)
        return ERANGE;
    const uint8_t *p = s->pictures + (size_t)ordinal * s->picture_bytes;
    *out = (struct kosdec_san_picture){p, s->mask_bytes ? p + s->color_bytes : NULL};
    return 0;
}

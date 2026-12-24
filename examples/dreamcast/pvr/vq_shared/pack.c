/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black
   Generate the two reference images and the exact shared group together. */
#include <stdalign.h>
#include <stdio.h>
#include <string.h>
#include "vq_shared.h"

enum {
    SIDE = 32, ENTRIES = 64, BOOK = 8 * ENTRIES, MAP = SIDE * SIDE / 4,
    SHARED = BOOK + 2 * MAP,
    RTT_W = SIDE * 2, RTT_H = SIDE,
};

static alignas(32) uint8_t control[2][BOOK + MAP];
static unsigned morton(unsigned x, unsigned y) {
    unsigned addr = 0;
    for (unsigned bit = 0; bit < 4; ++bit) {
        addr |= ((y >> bit) & 1u) << (2 * bit);
        addr |= ((x >> bit) & 1u) << (2 * bit + 1);
    }
    return addr;
}

static void make_assets(void) {
    for (unsigned k = 0; k < ENTRIES; ++k)
        for (unsigned t = 0; t < 4; ++t) {
            unsigned rgb = (((k + t * 7) & 31) << 11) |
                (((k * 9 + t * 11) & 63) << 5) | ((k * 3 + t * 17) & 31);
            control[0][k * 8 + t * 2] = rgb & 255;
            control[0][k * 8 + t * 2 + 1] = rgb >> 8;
        }
    memcpy(control[1], control[0], BOOK);
    for (unsigned i = 0; i < 2; ++i) {
        for (unsigned y = 0; y < 16; ++y)
            for (unsigned x = 0; x < 16; ++x) {
                unsigned j = morton(x, y);
                unsigned code = (x + (i ? 5 : 3) * y + i * 23) & 63;
                control[i][BOOK + j] = 192 + code;
            }
    }
}

static void emit(const uint8_t *bytes, size_t count) {
    puts("{");
    for (size_t i = 0; i < count; ++i)
        printf("%u,%s", bytes[i], i % 16 == 15 ? "\n" : "");
    puts("},");
}

int main(void) {
    make_assets();

    vq_texture_t inputs[2];
    const vq_texture_t *sources[2] = {&inputs[0], &inputs[1]};
    for (unsigned i = 0; i < 2; ++i) {
        inputs[i] = (vq_texture_t){.data=control[i], .bytes=BOOK+MAP,
            .codebook_bytes=BOOK, .index_base=256-ENTRIES, .entries=ENTRIES,
            .format=VQ_RGB565, .width=SIDE, .height=SIDE, .levels=1};
    }
    vq_shared_t asset = {0};
    if (vq_shared_pack_exact(sources, 2, &asset) ||
        asset.bytes != SHARED || asset.entries != ENTRIES)
        return 1;

    printf("enum { SIDE=%u, ENTRIES=%u, SHARED=%zu, RTT_W=%u, RTT_H=%u };\n",
           SIDE, ENTRIES, asset.bytes, RTT_W, RTT_H);
    printf("static alignas(32) uint8_t control[2][%zu] = {\n", sizeof(control[0]));
    emit(control[0], sizeof(control[0]));
    emit(control[1], sizeof(control[1]));
    puts("};\nstatic alignas(32) uint8_t payload[1][SHARED] = {");
    emit(asset.data, asset.bytes);
    puts("};\nstatic vq_shared_view_t views[] = {");
    for (size_t i = 0; i < asset.count; ++i) {
        const vq_shared_view_t *v = &asset.views[i];
        printf("{%u,%u,%zu,%zu,%u,%u},\n", v->width, v->height, v->index_offset,
               v->index_bytes, v->declared_entries, v->index_base);
    }
    puts("};");
    printf("static const vq_shared_t asset = {payload[0],SHARED,%zu,%zu,ENTRIES,views,%zu};\n",
           asset.useful_bytes, asset.min_vram_offset, asset.count);
    vq_shared_free(&asset);
    return fflush(stdout) || ferror(stdout);
}

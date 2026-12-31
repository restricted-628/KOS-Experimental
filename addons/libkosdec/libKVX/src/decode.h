#ifndef KVX_DECODE_H
#define KVX_DECODE_H
#include "wire.h"
#include <lz4.h>

/* Each 64x64 tile has 256 cells in PVR Y-first Morton order. The
   1024x512 index map is two adjacent 512x512 twiddle squares. */
static inline unsigned tile_slot(unsigned t) {
    /* Pre-interleave each row once. A patch then needs one byte lookup
       instead of a division by ten and a Morton interleave. */
#define KVX_ROW(y) (y), (y)+2, (y)+8, (y)+10, (y)+32, (y)+34, (y)+40, (y)+42, (y)+64, (y)+66
    static const uint8_t slots[] = {
        KVX_ROW(0), KVX_ROW(1), KVX_ROW(4), KVX_ROW(5),
        KVX_ROW(16), KVX_ROW(17), KVX_ROW(20)
    };
#undef KVX_ROW
    _Static_assert(sizeof(slots) == TILES, "unexpected tile grid");
    return slots[t];
}

typedef struct {
    _Alignas(32) uint8_t book[BOOK];
    uint32_t cells[87*TILE];
} kvx_texture;
_Static_assert(sizeof(kvx_texture)==DMA_BYTES,"unexpected texture padding");

/* A malformed record never becomes a DMA source. No reference chain. */
static inline int reconstruct(kvx_texture *out, uint8_t *scratch,
                              const kvx_op *op, const uint8_t *data) {
    if(op->kind == HOLD) return 0;
    if(op->kind == DIRECT)
        return LZ4_decompress_safe((const char *)data,(char *)out,
                                   op->base,DMA_BYTES)==DMA_BYTES ? 0 : -1;
    const uint8_t *base = data;
    if(op->kind == PACKED) {
        if(LZ4_decompress_safe((const char *)data,(char *)scratch,
                               op->base,BASE_BYTES) != BASE_BYTES)
            return -1;
        base = scratch;
    }
    uint32_t pattern[256];
    memcpy(out->book,base,BOOK);
    memcpy(pattern,base+BOOK,sizeof(pattern));
    const uint8_t *map = base + BOOK + PATTERNS;
    for(unsigned t=0;t<TILES;t++) {
        uint32_t *dst = out->cells + tile_slot(t)*TILE;
        for(unsigned i=0;i<TILE;i+=4) {
            dst[i]   = pattern[map[0]];
            dst[i+1] = pattern[map[1]];
            dst[i+2] = pattern[map[2]];
            dst[i+3] = pattern[map[3]];
            map += 4;
        }
    }
    unsigned first = 0;
    const uint8_t *patch = data + op->base;
    for(unsigned j=0;j<op->patches;j++,patch+=6) {
        unsigned at = patch[0] | patch[1]<<8;
        if(at < first || at >= CELLS) return -1;
        first = at+1;
        memcpy(&out->cells[tile_slot(at/TILE)*TILE+at%TILE],patch+2,4);
    }
    return 0;
}
#endif

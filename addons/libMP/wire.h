/* KallistiOS ##version##
   Shared, byte-oriented player encoding for LAN and persistent input. */
#ifndef MP_WIRE_H
#define MP_WIRE_H
#include <kos/multiplayer.h>
enum { PAD = 11, PAIR = 2 * PAD };

static inline uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
           (uint32_t)p[2] << 8 | p[3];
}

static inline void put32(uint8_t *p, uint32_t n) {
    p[0] = n >> 24;
    p[1] = n >> 16;
    p[2] = n >> 8;
    p[3] = n;
}

void mp_pack_pair(uint8_t *p, const mp_player_t *players);
mp_player_t mp_unpack_player(const uint8_t *p);
uint32_t mp_crc32(const uint8_t *p, size_t bytes);
#endif

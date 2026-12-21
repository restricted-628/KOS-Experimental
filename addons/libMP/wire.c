/* KallistiOS ##version## */
#include "wire.h"

void mp_pack_pair(uint8_t *p, const mp_player_t *players) {
    for(int i = 0; i < 2; ++i, p += PAD) {
        const mp_pad_t *pad = &players[i].pad;
        p[0] = players[i].source == MP_EMPTY ? 0 : players[i].connected ? 2 : 1;
        put32(p + 1, pad->buttons);
        p[5] = pad->joyx;
        p[6] = pad->joyy;
        p[7] = pad->joy2x;
        p[8] = pad->joy2y;
        p[9] = pad->ltrig;
        p[10] = pad->rtrig;
    }
}

mp_player_t mp_unpack_player(const uint8_t *p) {
    mp_player_t player = { .port = MP_NO_PORT, .source = *p ? MP_REMOTE : MP_EMPTY,
                           .connected = *p == 2 };
    if(player.connected)
        player.pad = (mp_pad_t){ get32(p + 1), (int8_t)p[5], (int8_t)p[6],
                                 (int8_t)p[7], (int8_t)p[8], p[9], p[10] };
    return player;
}

/* Reflected CRC-32. A small table keeps the SH-4 data footprint bounded. */
uint32_t mp_crc32(const uint8_t *p, size_t bytes) {
    static const uint32_t table[16] = {
        0, 0x1db71064, 0x3b6e20c8, 0x26d930ac,
        0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
        0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c
    };
    uint32_t crc = UINT32_MAX;
    while(bytes--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ table[crc & 15];
        crc = (crc >> 4) ^ table[crc & 15];
    }
    return ~crc;
}

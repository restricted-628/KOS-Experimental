/* KallistiOS ##version##
   Resident independent LZ4 Frame blocks. The caller has validated the
   descriptor with LZ4F_getFrameInfo and supplies the exact output size. */
#include "lz4_frame_internal.h"
#include <lz4.h>
#include <xxhash.h>
#include <errno.h>
#include <string.h>

/* Block headers and checksums need not be word aligned. */
static uint32_t read32(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int kos_lz4_decode_blocks(const uint8_t *src, size_t left, uint8_t *out,
                          size_t bytes, size_t block_bytes, const LZ4F_frameInfo_t *info) {
    size_t written = 0;
    for(;;) {
        if(left < 4)
            goto corrupt;
        uint32_t word = read32(src);
        src += 4;
        left -= 4;
        if(!word)
            break;
        size_t n = word & UINT32_C(0x7fffffff);
        if(n > block_bytes || n > left)
            goto corrupt;
        const uint8_t *payload = src;
        src += n;
        left -= n;
        if(info->blockChecksumFlag) {
            if(left < 4 || read32(src) != XXH32(payload, n, 0))
                goto corrupt;
            src += 4;
            left -= 4;
        }
        size_t room = bytes - written;
        if(word >> 31) {
            /* Empty raw blocks are valid and distinct from EndMark. */
            if(n > room)
                goto corrupt;
            memcpy(out + written, payload, n);
            written += n;
        }
        else {
            if(room > block_bytes)
                room = block_bytes;
            int produced = LZ4_decompress_safe((const char *)payload,
                (char *)(out + written), (int)n, (int)room);
            if(produced < 0)
                goto corrupt;
            written += (size_t)produced;
        }
    }
    if(written != bytes || left != (info->contentChecksumFlag ? 4u : 0u) ||
       (left && read32(src) != XXH32(out, bytes, 0)))
        goto corrupt;
    return 0;

corrupt:
    errno = EILSEQ;
    return -1;
}

/* KallistiOS ##version##
   Keep compression in a separate archive member for opt-in linking. */
#include "wire.h"
#include <errno.h>
#include <limits.h>
#include <lz4.h>
#include <string.h>
#include <stdlib.h>

static bool overlap(const void *src, size_t bytes, const void *dst, size_t capacity) {
    uintptr_t a = (uintptr_t)src, b = (uintptr_t)dst;
    return a <= b ? b - a < bytes : a - b < capacity;
}

size_t mp_replay_pack(const void *src, size_t bytes, void *dst, size_t capacity) {
    uint8_t *p = dst;
    if(!src || !dst || !bytes || bytes > LZ4_MAX_INPUT_SIZE || capacity <= 8 ||
       capacity - 8 > INT_MAX || overlap(src, bytes, dst, capacity)) {
        errno = EINVAL;
        return 0;
    }
    /* Keep the block compressor's working table off a Dreamcast stack. */
    void *state = malloc(LZ4_sizeofState());
    if(!state)
        return 0;
    int size = LZ4_compress_fast_extState(state, src, (char *)p + 8,
                                          bytes, capacity - 8, 1);
    free(state);
    if(!size) {
        errno = ENOSPC;
        return 0;
    }
    memcpy(p, "MPL1", 4);
    put32(p + 4, bytes);
    return 8 + (size_t)size;
}

size_t mp_replay_unpack(const void *src, size_t bytes, void *dst, size_t capacity) {
    const uint8_t *p = src;
    if(!src || !dst || bytes <= 8 || bytes - 8 > INT_MAX || memcmp(src, "MPL1", 4) ||
       overlap(src, bytes, dst, capacity)) {
        errno = EINVAL;
        return 0;
    }
    uint32_t size = get32(p + 4);
    if(!size || size > LZ4_MAX_INPUT_SIZE || size > capacity ||
       LZ4_decompress_safe((const char *)p + 8, dst, bytes - 8, size) != (int)size) {
        errno = EBADMSG;
        return 0;
    }
    return size;
}

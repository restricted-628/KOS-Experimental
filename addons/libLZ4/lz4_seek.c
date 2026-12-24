/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black */
#include "lz4_seek_internal.h"
#include <lz4.h>
#include <xxhash.h>
#include <stdlib.h>
#include <string.h>

static lz4_seek_t *open_file(lz4_seek_reader_t read_at, void *context, uint32_t span, int checked) {
    uint8_t header[KLS_HEADER];
    if(!read_at || !span || (span % KLS_SECTOR) || span > INT32_MAX) {
        errno = EINVAL;
        return NULL;
    }
    if(read_at(context, 0, header, sizeof(header)))
        return NULL;

    uint32_t size = kls_get(header + 4);
    uint32_t block = kls_get(header + 8);
    uint32_t count = kls_get(header + 12);
    if(memcmp(header, KLS_MAGIC, 4) ||
       (checked && XXH32(header, 20, 0) != kls_get(header + 20)) ||
       size > INT32_MAX || block < KLS_MIN || block > KLS_MAX ||
       (block & (block - 1)) || count != (size + block - 1) / block ||
       count > (span - KLS_HEADER) / KLS_ENTRY) {
        errno = EILSEQ;
        return NULL;
    }

    size_t bytes = count * KLS_ENTRY;
    lz4_seek_t *f = malloc(sizeof(*f) + KLS_ENTRY + bytes);
    if(!f)
        return NULL;
    f->read_at = read_at;
    f->context = context;
    f->checked = checked;
    f->span = span;
    f->size = size;
    f->block = block;
    kls_put(f->index, KLS_HEADER + bytes);
    uint8_t *index = f->index + KLS_ENTRY;
    if(bytes && read_at(context, KLS_HEADER, index, bytes)) {
        int error = errno;
        free(f);
        errno = error;
        return NULL;
    }
    if(!checked)
        return f;
    if(XXH32(index, bytes, 0) != kls_get(header + 16))
        goto corrupt;
    for(uint32_t i = 0; i < count; ++i) {
        if(!kls_range(f, i))
            goto corrupt;
    }
    if(kls_pad(kls_offset(f, count)) != span)
        goto corrupt;
    return f;

corrupt:
    free(f);
    errno = EILSEQ;
    return NULL;
}

lz4_seek_t *lz4_seek_open(lz4_seek_reader_t read_at, void *context, uint32_t span) {
    return open_file(read_at, context, span, 1);
}

lz4_seek_t *lz4_seek_open_packed(lz4_seek_reader_t read_at, void *context, uint32_t span) {
    return open_file(read_at, context, span, KOS_ASSET_CHECKS);
}

uint32_t lz4_seek_size(const lz4_seek_t *f) {
    return f->size;
}

size_t lz4_seek_block_size(const lz4_seek_t *f) {
    return f->block;
}

void lz4_seek_close(lz4_seek_t *f) {
    free(f);
}

int kls_verify(const lz4_seek_t *f, uint32_t i, const void *decoded) {
    uint32_t expected = kls_get(f->index + (i + 1) * KLS_ENTRY + 4);
    return XXH32(decoded, kls_bytes(f, i), 0) == expected ? 0 : kls_fail(EILSEQ);
}

int lz4_seek_read(const lz4_seek_t *f, uint32_t offset, void *dst,
                  size_t bytes, void *scratch, size_t capacity) {
    if(!kls_valid(f, offset, dst, bytes))
        return kls_fail(EINVAL);
    if(!bytes)
        return 0;
    int partial = offset % f->block ||
                  (offset + bytes != f->size && (offset + bytes) % f->block);
    if(!scratch || capacity < f->block * (partial ? 2u : 1u))
        return kls_fail(ENOBUFS);

    uint8_t *out = dst;
    while(bytes) {
        uint32_t i = offset / f->block, skip = offset % f->block;
        if(!f->checked && !kls_range(f, i))
            return kls_fail(EILSEQ);
        uint32_t start = kls_offset(f, i);
        size_t stored = kls_offset(f, i + 1) - start;
        size_t raw = kls_bytes(f, i);
        size_t take = raw - skip < bytes ? raw - skip : bytes;
        uint8_t *block = take == raw ? out : (uint8_t *)scratch + f->block;
        if(f->read_at(f->context, start, stored == raw ? block : scratch, stored))
            return -1;
        if(stored != raw && LZ4_decompress_safe(scratch, (char *)block,
                                                 stored, raw) != (int)raw)
            return kls_fail(EILSEQ);
        if(f->checked && kls_verify(f, i, block))
            return -1;
        if(take != raw)
            memcpy(out, block + skip, take);
        bytes -= take;
        out += take;
        offset += take;
    }
    return 0;
}

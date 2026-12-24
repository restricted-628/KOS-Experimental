/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black */
#include "lz4_seek_format.h"
#include <kos/lz4_seek.h>
#include <lz4.h>
#include <xxhash.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int read_at(void *context, uint32_t offset, void *dst, size_t bytes) {
    FILE *file = context;
    if(fseek(file, offset, SEEK_SET) || fread(dst, 1, bytes, file) != bytes) {
        errno = EIO;
        return -1;
    }
    return 0;
}

/* Check the finished temporary file with the same reader games use. */
static int verify(FILE *in, FILE *out, uint32_t span, uint32_t size,
                  uint32_t block, void *src, void *dst, void *scratch) {
    lz4_seek_t *file = lz4_seek_open(read_at, out, span);
    if(!file)
        return -1;
    int ok = lz4_seek_size(file) == size && lz4_seek_block_size(file) == block;
    for(uint32_t pos = 0; ok && pos < size; pos += block) {
        size_t n = size - pos < block ? size - pos : block;
        ok = !read_at(in, pos, src, n) &&
             !lz4_seek_read(file, pos, dst, n, scratch, block) &&
             !memcmp(src, dst, n);
    }
    lz4_seek_close(file);
    if(!ok)
        errno = EILSEQ;
    return ok ? 0 : -1;
}

static int pack(FILE *in, FILE *out, uint32_t size, uint32_t block) {
    uint32_t count = (size + block - 1) / block;
    size_t bytes = count * KLS_ENTRY;
    uint8_t *index = malloc(bytes ? bytes : 1);
    char *src = malloc(block), *dst = malloc(block);
    uint8_t header[KLS_HEADER] = KLS_MAGIC;
    uint32_t end = KLS_HEADER + bytes, raw = 0;
    int result = -1;

    if(!index || !src || !dst || fseek(out, end, SEEK_SET))
        goto done;
    for(uint32_t i = 0; i < count; ++i) {
        uint32_t left = size - i * block;
        uint32_t n = left < block ? left : block;
        if(fread(src, 1, n, in) != n) {
            errno = EIO;
            goto done;
        }
        int packed = LZ4_compress_default(src, dst, n, n - 1);
        uint32_t stored = packed ? (uint32_t)packed : n;
        raw += !packed;
        end += stored;
        if(kls_pad(end) > INT32_MAX) {
            errno = EFBIG;
            goto done;
        }
        if(fwrite(packed ? dst : src, 1, stored, out) != stored)
            goto done;
        kls_put(index + i * KLS_ENTRY, end);
        kls_put(index + i * KLS_ENTRY + 4, XXH32(src, n, 0));
    }
    if(fgetc(in) != EOF || ferror(in)) {
        errno = EIO;
        goto done;
    }
    static const char zeros[KLS_SECTOR];
    uint32_t padding = kls_pad(end) - end;
    if(fwrite(zeros, 1, padding, out) != padding || fseek(out, 0, SEEK_SET))
        goto done;
    kls_put(header + 4, size);
    kls_put(header + 8, block);
    kls_put(header + 12, count);
    kls_put(header + 16, XXH32(index, bytes, 0));
    kls_put(header + 20, XXH32(header, 20, 0));
    if(fwrite(header, 1, sizeof(header), out) != sizeof(header) ||
       fwrite(index, 1, bytes, out) != bytes || fflush(out))
        goto done;
    free(index);
    index = malloc(block);
    if(!index || verify(in, out, kls_pad(end), size, block, src, dst, index))
        goto done;
    printf("%u bytes -> %u bytes, %u compressed, %u stored\n",
           size, kls_pad(end), count - raw, raw);
    result = 0;
done:
    free(src);
    free(dst);
    free(index);
    return result;
}

int main(int argc, char **argv) {
    char *end;
    long kib = argc == 4 ? strtol(argv[3], &end, 10) : 32;
    if((argc != 3 && argc != 4) || (argc == 4 && *end) ||
       kib < 4 || kib > 64 || (kib & (kib - 1))) {
        fprintf(stderr, "usage: lz4pack input output [4|8|16|32|64]\n");
        return 2;
    }
    FILE *in = fopen(argv[1], "rb");
    struct stat src, dest;
    if(!in || fstat(fileno(in), &src)) {
        perror(argv[1]);
        return 1;
    }
    if(!S_ISREG(src.st_mode) || src.st_size > INT32_MAX ||
       (!stat(argv[2], &dest) && src.st_dev == dest.st_dev && src.st_ino == dest.st_ino)) {
        fprintf(stderr, "Expected a regular input under 2 GiB and a distinct output\n");
        return 1;
    }
    size_t n = strlen(argv[2]) + sizeof(".XXXXXX");
    char *tmp = malloc(n);
    if(!tmp)
        return 1;
    snprintf(tmp, n, "%s.XXXXXX", argv[2]);
    int fd = mkstemp(tmp);
    if(fd < 0) {
        perror(argv[2]);
        return 1;
    }
    FILE *out = fdopen(fd, "w+b");
    int rc = out ? pack(in, out, src.st_size, kib * 1024) : -1;
    if(out && fclose(out))
        rc = -1;
    if(rc || rename(tmp, argv[2])) {
        perror(argv[2]);
        unlink(tmp);
        rc = -1;
    }
    fclose(in);
    free(tmp);
    return rc ? 1 : 0;
}

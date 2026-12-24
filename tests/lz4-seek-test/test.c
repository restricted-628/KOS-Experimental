/* KallistiOS ##version##
   Delayed disc retirement and a deterministic single-entry decode queue. */
#include <kos/lz4_seek_iso.h>
#include <dc/fs_iso9660.h>
#include "lz4_seek_format.h"
#include <lz4.h>
#include <kosdec/afs.h>
#include <kos/asset_checks.h>
#if KOS_ASSET_CHECKS
#include <xxhash.h>
#endif
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t source[8 * KLS_MAX], disc[9 * KLS_MAX], out[sizeof(source) + 2];
static uint8_t scratch[2 * KLS_MAX];
static size_t span, pos, size;
static uint8_t *packed = disc + KLS_SECTOR;
static int shortage, blocked, fail_next, cancelled, overlaps;
struct cdrom_request { int active, polls; void *dst; size_t bytes; };
static cdrom_request_t dma;
struct lz4_block_service { int dummy; };
static lz4_block_service_t decoder;
static lz4_block_job_t *job;

static int read_at(void *ctx, uint32_t off, void *dst, size_t n) {
    assert(ctx == packed && off <= span && n <= span - off);
    memcpy(dst, packed + off, n);
    return 0;
}

static ptrdiff_t archive_read(void *ctx, uint64_t off, void *dst, size_t n) {
    assert(ctx == disc && off <= span + KLS_SECTOR && n <= span + KLS_SECTOR - off);
    memcpy(dst, disc + off, n);
    return n;
}

static int member_read(void *ctx, uint32_t off, void *dst, size_t n) {
    size_t used;
    if(kosdec_afs_read(ctx, off, dst, n, &used) != KOSDEC_AFS_OK || used != n) {
        errno = EIO;
        return -1;
    }
    return 0;
}

ssize_t fs_total(file_t fd) {
    assert(fd == 7);
    return KLS_SECTOR + span;
}

off_t fs_seek(file_t fd, off_t where, int origin) {
    assert(!dma.active && origin == SEEK_SET && where >= 0 && where <= fs_total(fd));
    return pos = where;
}

ssize_t fs_read(file_t fd, void *dst, size_t bytes) {
    assert(!dma.active && pos + bytes <= (size_t)fs_total(fd));
    memcpy(dst, disc + pos, bytes);
    pos += bytes;
    return bytes;
}

cdrom_request_t *fs_iso9660_read_direct_async(file_t fd, void *dst, size_t sectors,
                                              uint32_t timeout, void *cb, void *ctx) {
    assert(!dma.active && timeout && !cb && !ctx && sectors);
    assert(!(pos % KLS_SECTOR) && !((uintptr_t)dst % 32));
    assert(pos + sectors * KLS_SECTOR <= (size_t)fs_total(fd));
    if(fail_next) {
        fail_next = 0;
        errno = EIO;
        return NULL;
    }
    if(job) {
        uintptr_t src = (uintptr_t)job->source, start = (uintptr_t)dst;
        assert(src + job->source_bytes <= start || src >= start + sectors * KLS_SECTOR);
        ++overlaps;
    }
    dma = (cdrom_request_t){1, 0, dst, sectors * KLS_SECTOR};
    return &dma;
}

int cdrom_request_cancel(cdrom_request_t *r) {
    assert(r == &dma && r->active);
    ++cancelled;
    return 0; /* Device may still finish successfully. */
}

int cdrom_request_get_status(cdrom_request_t *r, cdrom_request_status_t *st) {
    assert(r == &dma && r->active);
    *st = (cdrom_request_status_t){ .state = CDROM_REQUEST_RUNNING };
    if(++r->polls > 1) {
        st->state = CDROM_REQUEST_COMPLETE;
        st->completed_bytes = st->data_bytes = r->bytes;
        st->io_completed_bytes = r->bytes - shortage;
    }
    return 0;
}

int cdrom_request_destroy(cdrom_request_t *r) {
    assert(r == &dma && r->active);
    if(r->polls < 3) {
        errno = EBUSY;
        return -1;
    }
    memcpy(r->dst, disc + pos, r->bytes);
    pos += r->bytes;
    r->active = 0;
    return 0;
}

int lz4_block_submit(lz4_block_service_t *s, lz4_block_job_t *j) {
    assert(s == &decoder && !job);
    if(blocked) {
        --blocked;
        errno = EAGAIN;
        return -1;
    }
    assert(!!j->consume == KOS_ASSET_CHECKS);
    job = j;
    return 0;
}

int lz4_block_cancel(lz4_block_job_t *j) {
    assert(j == job);
    errno = EBUSY;
    return -1;
}

int lz4_block_poll(const lz4_block_job_t *j, size_t *bytes) {
    assert(job == j && !bytes);
    job = NULL;
    if(LZ4_decompress_safe(j->source, j->destination, j->source_bytes,
                           j->destination_bytes) != (int)j->destination_bytes ||
       (j->consume && j->consume(j->destination, j->destination_bytes, NULL, 0, j->data))) {
        errno = EILSEQ;
        return -1;
    }
    return 1;
}

static int drain(lz4_seek_iso_t *s) {
    int rc, budget = 100;
    do {
        assert(--budget);
        rc = lz4_seek_iso_poll(s);
    } while(!rc);
    assert(!dma.active && !job);
    return rc;
}

static void check(lz4_seek_t *f, lz4_seek_iso_t *s, size_t off, size_t n) {
    for(int async = 0; async <= 1; ++async) {
        out[0] = out[n + 1] = 0x5a;
        memset(out + 1, 0xee, n);
        if(async) {
            assert(!lz4_seek_iso_start(s, off, out + 1, n));
            assert(drain(s) == 1);
        }
        else
            assert(!lz4_seek_read(f, off, out + 1, n, scratch, sizeof(scratch)));
        assert(!memcmp(source + off, out + 1, n));
        assert(out[0] == 0x5a && out[n + 1] == 0x5a);
    }
}

static size_t load(const char *path, uint8_t *dst, size_t cap) {
    FILE *input = fopen(path, "rb");
    assert(input);
    size_t n = fread(dst, 1, cap, input);
    assert(feof(input));
    fclose(input);
    return n;
}

int main(int argc, char **argv) {
    assert(argc == 3);
    size = load(argv[1], source, sizeof(source));
    span = load(argv[2], packed, sizeof(disc) - KLS_SECTOR);
    assert(span && !(span % KLS_SECTOR));
    struct kosdec_afs archive;
    struct kosdec_afs_member member;
    memcpy(disc, "AFS", 4);
    kls_put(disc + 4, 1);
    kls_put(disc + 8, KLS_SECTOR);
    kls_put(disc + 12, span);
    assert(!kosdec_afs_open(&archive, archive_read, disc, span + KLS_SECTOR));
    assert(!kosdec_afs_get(&archive, 0, &member));
#if !KOS_ASSET_CHECKS
    /* Stale header, index and block hashes cannot affect either reader. */
    packed[16] ^= 1;
    packed[20] ^= 1;
    if(size) packed[KLS_HEADER + 4] ^= 1;
#endif
    lz4_seek_t *f = lz4_seek_open(member_read, &member, member.bytes);
    lz4_seek_iso_t *s = lz4_seek_iso_open(7, member.offset, member.bytes, &decoder, 100);
    assert(f && s && lz4_seek_size(f) == size && lz4_seek_iso_size(s) == size);
    size_t block = lz4_seek_block_size(f);
    assert(!lz4_seek_iso_open(7, 1, span, &decoder, 100));
    assert(!lz4_seek_open(read_at, packed, span - 1));
    assert(!lz4_seek_read(f, 0, out, size, scratch, block));
    assert(!memcmp(out, source, size));
    assert(lz4_seek_iso_read_at(s, UINT64_MAX, out, 1) == 0);
    assert(lz4_seek_iso_read_at(s, 0, out, size + 1) == (ptrdiff_t)size);
    assert(!memcmp(out, source, size));
    check(f, s, size, 0);
    assert(lz4_seek_iso_start(s, size, out, 1) < 0 && errno == EINVAL);
    assert(lz4_seek_read(f, 1, out, SIZE_MAX, scratch, sizeof(scratch)) < 0);
    blocked = 2;
    check(f, s, 0, size);
    if(size > block) {
        assert(overlaps && !blocked);
        assert(lz4_seek_read(f, 1, out, 1, scratch, block) < 0 && errno == ENOBUFS);
        check(f, s, block - 1, 2);
        check(f, s, size - 1, 1);
        for(int i = 0; i < 80; ++i) {
            size_t off = rand() % size;
            check(f, s, off, rand() % (size - off + 1));
        }
        assert(!lz4_seek_iso_start(s, 0, out, size));
        for(int i = 0; i < 30 && !(job && dma.active); ++i)
            assert(!lz4_seek_iso_poll(s));
        assert(job && dma.active);
        assert(lz4_seek_iso_read_at(s, 0, out, 1) < 0 && errno == EBUSY);
        assert(!lz4_seek_iso_cancel(s) && cancelled);
        assert(lz4_seek_iso_close(s) < 0 && errno == EBUSY);
        assert(lz4_seek_iso_start(s, 0, out, 1) < 0 && errno == EBUSY);
        assert(drain(s) < 0 && errno == ECANCELED);
        assert(!lz4_seek_iso_start(s, 0, out, size));
        fail_next = 1;
        assert(drain(s) < 0 && errno == EIO);
        shortage = 1;
        assert(!lz4_seek_iso_start(s, 0, out, size));
        assert(drain(s) < 0 && errno == EIO);
        shortage = 0;
        uint32_t first = KLS_HEADER + KLS_ENTRY * kls_get(packed + 12);
        uint32_t second = kls_get(packed + KLS_HEADER);
#if KOS_ASSET_CHECKS
        for(int i = 0; i < 2; ++i) {
            uint32_t bad = i ? second : first + 1;
            packed[bad] ^= 0x80;
            assert(lz4_seek_read(f, 0, out, size, scratch, sizeof(scratch)) < 0);
            assert(!lz4_seek_iso_start(s, 0, out, size));
            assert(drain(s) < 0 && errno == EILSEQ);
            packed[bad] ^= 0x80;
        }
        check(f, s, 0, size);
        packed[KLS_HEADER] ^= 1;
        assert(!lz4_seek_open(read_at, packed, span));
        kls_put(packed + KLS_HEADER, first);
        kls_put(packed + 16, XXH32(packed + KLS_HEADER, first - KLS_HEADER, 0));
        kls_put(packed + 20, XXH32(packed, 20, 0));
        assert(!lz4_seek_open(read_at, packed, span));
        kls_put(packed + KLS_HEADER, second);
        kls_put(packed + 16, XXH32(packed + KLS_HEADER, first - KLS_HEADER, 0));
        kls_put(packed + 20, XXH32(packed, 20, 0));
#else
        kls_put(packed + KLS_HEADER, first);
        lz4_seek_t *bad = lz4_seek_open(read_at, packed, span);
        assert(bad && lz4_seek_read(bad, 0, out, size, scratch, sizeof(scratch)) < 0);
        assert(errno == EILSEQ);
        lz4_seek_close(bad);
        kls_put(packed + KLS_HEADER, second);
#endif
    }
    lz4_seek_close(f);
    assert(!lz4_seek_iso_close(s));
    f = lz4_seek_open_packed(member_read, &member, member.bytes);
    s = lz4_seek_iso_open_packed(7, member.offset, member.bytes, &decoder, 100);
    assert(f && s);
    check(f, s, 0, size);
    if(size > 2)
        check(f, s, 1, size - 2);
    lz4_seek_close(f);
    assert(!lz4_seek_iso_close(s));
    packed[0] ^= 1;
    assert(!lz4_seek_open(read_at, packed, span));
    return 0;
}

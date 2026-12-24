/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black */
#include <kos/lz4_seek_iso.h>
#include <dc/fs_iso9660.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "lz4_seek_internal.h"

struct lz4_seek_iso {
    file_t fd;
    lz4_seek_t *file;
    lz4_block_service_t *decoder;
    uint32_t base, timeout;
    uint8_t *arena, *partial;
    size_t window;

    bool active, decoding;
    int error;
    uint8_t *dst;
    uint32_t offset, limit;
    lz4_block_job_t job;
    cdrom_request_t *request;
    unsigned slot;
    uint32_t first, end;
};

static int metadata(void *ctx, uint32_t offset, void *dst, size_t bytes) {
    lz4_seek_iso_t *s = ctx;
    off_t pos = s->base + offset;
    if(fs_seek(s->fd, pos, SEEK_SET) != pos)
        return kls_fail(EIO);
    ssize_t n = fs_read(s->fd, dst, bytes);
    return n == (ssize_t)bytes ? 0 : kls_fail(n < 0 ? errno : EIO);
}

static lz4_seek_iso_t *open_file(file_t fd, uint32_t base, uint32_t span,
                                  lz4_block_service_t *decoder, uint32_t timeout, int checked) {
    if(!decoder || !timeout || base % KLS_SECTOR || base > INT32_MAX ||
       span > INT32_MAX - base) {
        errno = EINVAL;
        return NULL;
    }
    ssize_t total = fs_total(fd);
    if(total < 0 || (uint32_t)total < base + span) {
        if(total >= 0)
            errno = EINVAL;
        return NULL;
    }
    lz4_seek_iso_t *s = calloc(1, sizeof(*s));
    if(!s)
        return NULL;
    s->base = base;
    s->fd = fd;
    s->decoder = decoder;
    s->timeout = timeout;
    s->file = checked ? lz4_seek_open(metadata, s, span) :
                        lz4_seek_open_packed(metadata, s, span);
    if(s->file) {
        s->window = s->file->block + KLS_SECTOR;
        s->arena = aligned_alloc(32, 2 * s->window + s->file->block);
        if(s->arena) {
            s->partial = s->arena + 2 * s->window;
            return s;
        }
    }
    int error = errno;
    lz4_seek_iso_close(s);
    errno = error;
    return NULL;
}

lz4_seek_iso_t *lz4_seek_iso_open(file_t fd, uint32_t base, uint32_t span,
                                  lz4_block_service_t *decoder, uint32_t timeout) {
    return open_file(fd, base, span, decoder, timeout, 1);
}

lz4_seek_iso_t *lz4_seek_iso_open_packed(file_t fd, uint32_t base, uint32_t span,
                                  lz4_block_service_t *decoder, uint32_t timeout) {
    return open_file(fd, base, span, decoder, timeout, KOS_ASSET_CHECKS);
}

uint32_t lz4_seek_iso_size(const lz4_seek_iso_t *s) {
    return s->file->size;
}

ptrdiff_t lz4_seek_iso_read_at(void *context, uint64_t offset, void *dst, size_t bytes) {
    lz4_seek_iso_t *s = context;
    if(!s || (!dst && bytes))
        return kls_fail(EINVAL);
    if(s->active)
        return kls_fail(EBUSY);
    if(offset >= s->file->size)
        return 0;
    size_t left = s->file->size - offset;
    if(bytes > left)
        bytes = left;
    if(lz4_seek_read(s->file, offset, dst, bytes, s->arena, 2 * s->window))
        return -1;
    return (ptrdiff_t)bytes;
}

int lz4_seek_iso_close(lz4_seek_iso_t *s) {
    if(!s)
        return 0;
    if(s->active)
        return kls_fail(EBUSY);
    free(s->arena);
    lz4_seek_close(s->file);
    free(s);
    return 0;
}

/* Coalesce consecutive blocks into one bounded sector window. A block
   crossing its end is read in full into the other slot. The worker retains
   its own pointer into the previous slot until lz4_block_poll retires it. */
static int fetch(lz4_seek_iso_t *s, uint32_t i) {
    lz4_seek_t *f = s->file;
    uint32_t start = kls_offset(f, i);
    uint32_t end = kls_offset(f, i + 1);
    if(!f->checked && !kls_range(f, i))
        return kls_fail(EILSEQ);
    if(start >= s->first && end <= s->end)
        return 0;

    uint32_t first = start & ~(KLS_SECTOR - 1);
    uint32_t last = (s->limit - 1) / f->block;
    while(i < last && kls_offset(f, i + 2) - first <= s->window &&
          (f->checked || kls_range(f, i + 1)))
        end = kls_offset(f, ++i + 1);
    off_t pos = s->base + first;
    if(fs_seek(s->fd, pos, SEEK_SET) != pos)
        return kls_fail(EIO);
    s->slot ^= 1;
    s->first = first;
    s->end = kls_pad(end);
    s->request = fs_iso9660_read_direct_async(s->fd, s->arena + s->slot * s->window,
        (s->end - first) / KLS_SECTOR, s->timeout, NULL, NULL);
    return s->request ? 0 : -1;
}

int lz4_seek_iso_start(lz4_seek_iso_t *s, uint32_t offset, void *dst, size_t bytes) {
    if(!s || !kls_valid(s->file, offset, dst, bytes))
        return kls_fail(EINVAL);
    if(s->active)
        return kls_fail(EBUSY);
    s->dst = dst;
    s->offset = offset;
    s->limit = offset + bytes;
    s->error = 0;
    s->end = 0;
    if(bytes && fetch(s, offset / s->file->block))
        return -1;
    s->active = true;
    return 0;
}

static void abort_range(lz4_seek_iso_t *s, int error) {
    if(s->error)
        return;
    s->error = error ? error : EIO;
    if(s->request)
        (void)cdrom_request_cancel(s->request);
    if(s->decoding)
        (void)lz4_block_cancel(&s->job);
}

int lz4_seek_iso_cancel(lz4_seek_iso_t *s) {
    if(!s || !s->active)
        return kls_fail(EINVAL);
    abort_range(s, ECANCELED);
    return 0;
}

static void reap(lz4_seek_iso_t *s) {
    cdrom_request_status_t status;
    if(cdrom_request_get_status(s->request, &status) < 0) {
        abort_range(s, errno);
        return;
    }
    if(status.state == CDROM_REQUEST_QUEUED || status.state == CDROM_REQUEST_RUNNING)
        return;
    if(cdrom_request_destroy(s->request) < 0) {
        if(errno != EBUSY)
            abort_range(s, errno);
        return;
    }
    s->request = NULL;
    size_t bytes = s->end - s->first;
    if(status.state != CDROM_REQUEST_COMPLETE || status.result || status.error ||
       status.completed_bytes != bytes || status.data_bytes != bytes ||
       status.io_completed_bytes != bytes)
        abort_range(s, status.error);
}

/* The owner does not advance offset while this job is borrowed. */
static int verify(void *out, size_t bytes, void *scratch, size_t capacity, void *ctx) {
    lz4_seek_iso_t *s = ctx;
    (void)bytes;
    (void)scratch;
    (void)capacity;
    return kls_verify(s->file, s->offset / s->file->block, out) ? EILSEQ : 0;
}

static void advance(lz4_seek_iso_t *s, const uint8_t *block) {
    uint32_t skip = s->offset % s->file->block;
    size_t take = s->file->block - skip;
    if(take > s->limit - s->offset)
        take = s->limit - s->offset;
    if(block != s->dst)
        memcpy(s->dst, block + skip, take);
    s->dst += take;
    s->offset += take;
}

static void dispatch(lz4_seek_iso_t *s) {
    lz4_seek_t *f = s->file;
    uint32_t i = s->offset / f->block;
    uint32_t start = kls_offset(f, i);
    size_t stored = kls_offset(f, i + 1) - start;
    size_t bytes = kls_bytes(f, i);
    uint8_t *src = s->arena + s->slot * s->window + (start - s->first);
    if(stored == bytes) {
        if(f->checked && kls_verify(f, i, src)) {
            abort_range(s, EILSEQ);
            return;
        }
        advance(s, src);
    }
    else {
        bool whole = !(s->offset % f->block) && s->limit - s->offset >= bytes;
        s->job = (lz4_block_job_t) {
            .source = src, .source_bytes = stored,
            .destination = whole ? s->dst : s->partial, .destination_bytes = bytes,
            .consume = f->checked ? verify : NULL, .data = s
        };
        if(lz4_block_submit(s->decoder, &s->job)) {
            if(errno != EAGAIN)
                abort_range(s, errno);
            return;
        }
        s->decoding = true;
    }
    if(i < (s->limit - 1) / f->block && fetch(s, i + 1))
        abort_range(s, errno);
}

int lz4_seek_iso_poll(lz4_seek_iso_t *s) {
    if(!s || !s->active)
        return kls_fail(EINVAL);
    if(s->request)
        reap(s);
    if(s->decoding) {
        int rc = lz4_block_poll(&s->job, NULL);
        if(!rc)
            return 0;
        s->decoding = false;
        if(rc < 0)
            abort_range(s, errno);
        else if(!s->error)
            advance(s, s->job.destination);
    }
    if(s->request)
        return 0;
    if(!s->error && s->offset < s->limit)
        dispatch(s);
    if(s->request || s->decoding || (!s->error && s->offset < s->limit))
        return 0;
    s->active = false;
    return s->error ? kls_fail(s->error) : 1;
}

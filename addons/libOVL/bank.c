/* KallistiOS ##version##
   Serialized bank owner. A request owns its destination through destruction. */
#include <kos/asset_checks.h>
#include <kos/ovl_bank.h>
#include <kos/fs.h>
#include <kos/thread.h>
#include <kos/irq.h>
#include <dc/fs_iso9660.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#define SECTOR 2048u

typedef struct {
    void *cookie;
    uint8_t *data;
    size_t direct;
} bank_item_t;

struct ovl_bank {
    const ovl_bank_catalog_t *catalog;
    ovl_bank_options_t options;
    ovl_bank_stats_t stats;
    ovl_bank_token_t *tokens;
    uint64_t generation;
    enum { PREPARING, READY, ACTIVE, RETIRING, DRAINING } state;
    int error;
    file_t fd;
    cdrom_request_t *request;
    uint8_t *scratch;
    size_t current, buffered, transferred, pending;
    bank_item_t items[];
};

static int fail(int code) {
    errno = code;
    return -1;
}

static int check_catalog(const ovl_bank_catalog_t *c, const ovl_bank_options_t *o) {
    if(!c || !o || !c->assets || !c->count || c->file_bytes > INT32_MAX ||
       c->count > (SIZE_MAX - sizeof(ovl_bank_t)) / sizeof(bank_item_t))
        return fail(EINVAL);
    /* Production uses bank.py's immutable resident directory. */
    if(!KOS_ASSET_CHECKS) return 0;
    size_t end = 0;
    for(size_t i = 0; i < c->count; ++i) {
        const ovl_bank_asset_t *a = &c->assets[i];
        if(!a->id || (unsigned)a->kind > OVL_BANK_PACKAGE || a->alignment != 32 ||
           (a->kind == OVL_BANK_TEXTURE && !a->layout) ||
           a->offset != end || a->span != ((a->encoded + SECTOR - 1) & ~(SECTOR - 1)) ||
           a->span > c->file_bytes - end ||
           (a->required_count && !a->requires_ids) || a->required_count > i)
            return fail(EINVAL);
        for(size_t j = 0; j < i; ++j)
            if(c->assets[j].id == a->id) return fail(EEXIST);
        for(size_t k = 0; k < a->required_count; ++k) {
            for(size_t m = 0; m < k; ++m)
                if(a->requires_ids[k] == a->requires_ids[m]) return fail(EEXIST);
            size_t j = 0;
            while(j < i && c->assets[j].id != a->requires_ids[k]) ++j;
            if(j == i) return fail(EINVAL);
        }
        end += a->span;
    }
    return end == c->file_bytes ? 0 : fail(EINVAL);
}

static int reserve_items(ovl_bank_t *b) {
    ovl_bank_target_t *t = &b->options.textures;
    size_t remaining = b->options.ram_limit - b->stats.ram_bytes;
    for(size_t i = 0; i < b->catalog->count; ++i) {
        const ovl_bank_asset_t *a = &b->catalog->assets[i];
        bank_item_t *item = &b->items[i];
        /* Bound the actual transfer and decode buffers as we reserve them. */
        if(!a->bytes || a->bytes > INT_MAX || !a->encoded || a->encoded > a->span ||
           (!a->compressed && a->encoded != a->bytes) ||
           ((a->offset | a->span) & (SECTOR - 1)) ||
           a->offset > b->catalog->file_bytes || a->span > b->catalog->file_bytes - a->offset)
            return fail(EINVAL);
        if(a->compressed && !b->options.decode) return fail(ENOTSUP);
        size_t scratch = 0;
        if(a->kind == OVL_BANK_TEXTURE) {
            if(!t->reserve || !t->release || !t->copy || !t->publish) return fail(EINVAL);
            size_t capacity = 0;
            void *dst = NULL;
            int stage = t->reserve(t->context, b->catalog, a, &item->cookie, &dst, &capacity);
            if(stage < 0) return -1;
            if(!item->cookie) return fail(EINVAL);
            if(!dst) {
                ++b->stats.shared;
                continue;
            }
            if(capacity < a->bytes || ((uintptr_t)dst & 31)) return fail(EINVAL);
            item->data = dst;
            if(!a->compressed && !stage && !b->options.stage_textures) {
                item->direct = a->span <= capacity ? a->span : a->encoded & ~(SECTOR - 1);
            }
            scratch = a->span - item->direct;
            if(a->compressed) {
                if(a->bytes > SIZE_MAX - scratch - 31) return fail(EOVERFLOW);
                scratch += (a->bytes + 31u) & ~31u;
            }
        }
        else {
            size_t bytes = a->compressed ? (a->bytes + 31u) & ~31u : a->span;
            if(bytes > remaining) return fail(ENOSPC);
            item->data = aligned_alloc(32, bytes);
            if(!item->data) return fail(ENOMEM);
            remaining -= bytes;
            if(a->compressed) scratch = a->span;
            else item->direct = a->span;
        }
        if(scratch > b->stats.scratch_bytes) b->stats.scratch_bytes = scratch;
        if(b->stats.scratch_bytes > remaining) return fail(ENOSPC);
    }
    if(b->stats.scratch_bytes) {
        b->scratch = aligned_alloc(32, b->stats.scratch_bytes);
        if(!b->scratch) return fail(ENOMEM);
    }
    b->stats.ram_bytes = b->options.ram_limit - remaining + b->stats.scratch_bytes;
    return 0;
}

int ovl_bank_prepare_async(ovl_bank_t **out, const char *path,
                           const ovl_bank_catalog_t *catalog, const ovl_bank_options_t *options) {
    if(!out || *out || !path || strncmp(path, "/cd/", 4)) return fail(EINVAL);
    if(irq_inside_int()) return fail(EPERM);
    if(thd_current && (thd_current->flags & THD_SERVICE_EXECUTOR)) return fail(EDEADLK);
    if(check_catalog(catalog, options) < 0) return -1;
    if(fs_iso9660_get_backend() != FS_ISO9660_BACKEND_DIRECT) return fail(ENOTSUP);
    size_t bytes = sizeof(ovl_bank_t) + catalog->count * sizeof(bank_item_t);
    if(bytes > options->ram_limit) return fail(ENOSPC);
    ovl_bank_t *b = calloc(1, bytes);
    if(!b) return fail(ENOMEM);
    b->catalog = catalog;
    b->options = *options;
    b->stats.ram_bytes = bytes;
    b->fd = fs_open(path, O_RDONLY);
    if(b->fd == FILEHND_INVALID) {
        free(b);
        return -1;
    }
    *out = b;
    ssize_t total = fs_total(b->fd);
    if(total != (ssize_t)catalog->file_bytes || reserve_items(b) < 0) {
        int saved = total >= 0 && total != (ssize_t)catalog->file_bytes ? EIO : errno;
        b->state = DRAINING;
        b->error = saved;
        ovl_bank_retire(out);
        return fail(saved);
    }
    return 0;
}

/* No user callback. Even after terminal status the driver may still own
   request bookkeeping. Never expose a buffer until destroy succeeds. */
static int reap(ovl_bank_t *b, bool discard) {
    cdrom_request_status_t s;
    if(cdrom_request_get_status(b->request, &s) < 0) return -1;
    if(s.state == CDROM_REQUEST_QUEUED || s.state == CDROM_REQUEST_RUNNING) return 0;
    if(cdrom_request_destroy(b->request) < 0) return errno == EBUSY ? 0 : -1;
    b->request = NULL;
    if(discard) return 1;
    if(s.state != CDROM_REQUEST_COMPLETE || s.result || s.error ||
       s.completed_bytes != b->pending || s.data_bytes != b->pending ||
       s.io_completed_bytes != b->pending)
        return fail(s.error ? s.error : EIO);
    b->transferred += b->pending;
    b->stats.sectors += b->pending / SECTOR;
    return 1;
}

static int read_item(ovl_bank_t *b, const ovl_bank_asset_t *a, bank_item_t *item,
                     size_t extra) {
    if(!item->data) return 1; /* Already resident. */
    if(b->request) {
        int status = reap(b, false);
        if(status <= 0) return status;
    }
    if(b->transferred < a->span) {
        bool direct = b->transferred < item->direct;
        size_t offset = a->offset + b->transferred;
        if(fs_seek(b->fd, offset, SEEK_SET) != (off_t)offset) return fail(EIO);
        b->pending = direct ? item->direct + extra : a->span - item->direct;
        b->request = fs_iso9660_read_direct_async(b->fd, direct ? item->data : b->scratch,
            b->pending / SECTOR, b->options.timeout_ms, NULL, NULL);
        return b->request ? 0 : -1;
    }
    return 1;
}

/* A run is contiguous in BOTH the file and reserved texture memory. Never
   absorb CPU allocations, shared records, staged tails or compressed data.
   Limit batching to 64 sectors so other drive users get a turn. */
static size_t direct_run(const ovl_bank_t *b, size_t first, size_t *extra) {
    const ovl_bank_asset_t *assets = b->catalog->assets;
    const bank_item_t *start = &b->items[first];
    size_t end = first + 1;
    *extra = 0;
    if(!start->cookie || !start->data || start->direct != assets[first].span)
        return end;
    size_t span = start->direct;
    while(end < b->catalog->count && span < 64 * SECTOR) {
        const bank_item_t *next = &b->items[end];
        if(!next->cookie || !next->data || next->direct != assets[end].span ||
           next->direct > 64 * SECTOR - span ||
           assets[end].offset != assets[first].offset + span ||
           (uintptr_t)next->data != (uintptr_t)start->data + span)
            break;
        span += next->direct;
        ++end;
    }
    *extra = span - start->direct;
    return end;
}

int ovl_bank_read_ahead(ovl_bank_t *b, bool (*stop)(void *), void *data) {
    if(!b || b->state != PREPARING || b->request || b->transferred ||
       b->buffered != b->current)
        return fail(EINVAL);
    if(irq_inside_int() || (thd_current && (thd_current->flags & THD_SERVICE_EXECUTOR)))
        return fail(EDEADLK);
    while(b->buffered < b->catalog->count) {
        size_t i = b->buffered, extra;
        const ovl_bank_asset_t *asset = &b->catalog->assets[i];
        bank_item_t *item = &b->items[i];
        size_t end = direct_run(b, i, &extra);
        for(;;) {
            if(stop && stop(data)) {
                ovl_bank_cancel(b);
                return fail(ECANCELED);
            }
            int rc = read_item(b, asset, item, extra);
            if(rc < 0) goto failed;
            if(rc) break;
            /* A short wait bounds cancellation latency. The drive request
               keeps its own execution deadline across these waits. */
            if(cdrom_request_wait(b->request, stop ? 10 : 0, NULL) < 0 &&
               errno != ETIMEDOUT)
                goto failed;
        }
        b->transferred = 0;
        b->buffered = end;
        /* One scratch buffer. Hand control back before reusing its bytes. */
        if(item->data && item->direct < asset->span)
            break;
    }
    return 0;
failed:
    b->state = DRAINING;
    b->error = errno ? errno : EIO;
    return fail(b->error);
}

static int finish_item(ovl_bank_t *b, const ovl_bank_asset_t *a, bank_item_t *item) {
    if(!item->data) return 1;
    size_t prefix = item->direct < a->encoded ? item->direct : a->encoded;
    const void *staged = b->scratch;
    if(a->compressed) {
        uint8_t *dst = item->cookie ? b->scratch + a->span : item->data;
        if(b->options.decode((const char *)b->scratch, (char *)dst,
                             a->encoded, a->bytes) != (int)a->bytes)
            return fail(EILSEQ);
        staged = dst;
    }
    if(item->cookie) {
        ovl_bank_target_t *t = &b->options.textures;
        if(prefix < a->bytes && t->copy(t->context, item->cookie, prefix,
                                        staged, a->bytes - prefix) < 0)
            return -1;
        if(t->publish(t->context, item->cookie) < 0) return -1;
        b->stats.direct_bytes += prefix;
        b->stats.staged_bytes += a->bytes - prefix;
    }
    return 1;
}

int ovl_bank_poll(ovl_bank_t *b) {
    if(!b) return fail(EINVAL);
    if(b->state == READY) return 1;
    if(b->state != PREPARING) return fail(b->error ? b->error : EINVAL);
    if(b->current == b->buffered) {
        int result = read_item(b, &b->catalog->assets[b->current], &b->items[b->current], 0);
        if(result < 0) goto failed;
        if(!result) return 0;
        b->transferred = 0;
        ++b->buffered;
    }
    while(b->current < b->buffered) {
        if(finish_item(b, &b->catalog->assets[b->current], &b->items[b->current]) < 0)
            goto failed;
        ++b->current;
    }
    if(b->current < b->catalog->count) return 0;
    file_t fd = b->fd;
    b->fd = FILEHND_INVALID;
    if(fs_close(fd) < 0) goto failed;
    free(b->scratch);
    b->scratch = NULL;
    b->state = READY;
    return 1;
failed:
    b->state = DRAINING;
    b->error = errno ? errno : EIO;
    return fail(b->error);
}

int ovl_bank_prepare(ovl_bank_t **out, const char *path,
                     const ovl_bank_catalog_t *catalog, const ovl_bank_options_t *options) {
    if(ovl_bank_prepare_async(out, path, catalog, options) < 0) return -1;
    int status;
    while((status = ovl_bank_poll(*out)) == 0)
        thd_pass();
    return status < 0 ? -1 : 0;
}

int ovl_bank_get_stats(const ovl_bank_t *b, ovl_bank_stats_t *stats) {
    if(!b || !stats) return fail(EINVAL);
    *stats = b->stats;
    return 0;
}

int ovl_bank_deactivate(ovl_bank_group_t *g) {
    if(!g || !g->active) return fail(EINVAL);
    g->active->state = RETIRING;
    g->active = NULL;
    return 0;
}

int ovl_bank_activate(ovl_bank_group_t *g, ovl_bank_t *b) {
    if(!g || !b || b->state != READY) return fail(EINVAL);
    if(g->generation == UINT64_MAX) return fail(EOVERFLOW);
    if(g->active) ovl_bank_deactivate(g);
    b->generation = ++g->generation;
    b->state = ACTIVE;
    g->active = b;
    return 0;
}

int ovl_bank_acquire(ovl_bank_group_t *g, ovl_bank_token_t *token) {
    if(!g || !token) return fail(EINVAL);
    if(token->bank) return fail(EBUSY);
    if(!g->active) return fail(ENOENT);
    *token = (ovl_bank_token_t){g->active, g->active->tokens, g->generation};
    g->active->tokens = token;
    return 0;
}

static ovl_bank_token_t **find_token(const ovl_bank_token_t *token) {
    if(!token || !token->bank || token->generation != token->bank->generation) return NULL;
    ovl_bank_token_t **link = &token->bank->tokens;
    while(*link && *link != token) link = &(*link)->next;
    return *link ? link : NULL;
}

int ovl_bank_get(const ovl_bank_token_t *token, uint32_t id, ovl_bank_view_t *view) {
    if(!view || !find_token(token)) return fail(EINVAL);
    ovl_bank_t *b = token->bank;
    for(size_t i = 0; i < b->catalog->count; ++i) {
        const ovl_bank_asset_t *a = &b->catalog->assets[i];
        if(a->id == id) {
            void *cookie = b->items[i].cookie;
            *view = (ovl_bank_view_t){a, cookie ? NULL : b->items[i].data, cookie};
            return 0;
        }
    }
    return fail(ENOENT);
}

int ovl_bank_release(ovl_bank_token_t *token) {
    ovl_bank_token_t **link = find_token(token);
    if(!link) return fail(EINVAL);
    *link = token->next;
    *token = (ovl_bank_token_t){0};
    return 0;
}

int ovl_bank_cancel(ovl_bank_t *b) {
    if(!b || b->state == ACTIVE || b->state == RETIRING) return fail(EINVAL);
    b->state = DRAINING;
    if(!b->error) b->error = ECANCELED;
    return b->request ? cdrom_request_cancel(b->request) : 0;
}

int ovl_bank_retire(ovl_bank_t **bank) {
    if(!bank || !*bank) return fail(EINVAL);
    ovl_bank_t *b = *bank;
    if(b->state == ACTIVE || b->tokens) return fail(EBUSY);
    if(b->state == PREPARING && ovl_bank_cancel(b) < 0) return -1;
    if(b->request) {
        int result = reap(b, true);
        if(result <= 0) return result < 0 ? -1 : fail(EAGAIN);
    }
    b->state = DRAINING;
    if(b->fd != FILEHND_INVALID) {
        file_t fd = b->fd;
        b->fd = FILEHND_INVALID;
        if(fs_close(fd) < 0) return -1;
    }
    ovl_bank_target_t *t = &b->options.textures;
    for(size_t i = b->catalog->count; i; --i) {
        bank_item_t *item = &b->items[i - 1];
        if(item->cookie) {
            if(t->release(t->context, item->cookie) < 0) return -1;
        }
        else free(item->data);
        *item = (bank_item_t){0};
    }
    free(b->scratch);
    free(b);
    *bank = NULL;
    return 0;
}

/* KallistiOS ##version## */
#include <dc/sound/cache.h>
#include <errno.h>

static int fail(int error) {
    errno = error;
    return -1;
}

static snd_cache_entry_t *lookup(snd_cache_t *c, uint32_t id) {
    if(!c || !c->entries || !c->count || !id) {
        errno = EINVAL;
        return NULL;
    }
    for(size_t i = 0; i < c->count; ++i)
        if(c->entries[i].id == id)
            return &c->entries[i];
    errno = ENOENT;
    return NULL;
}

static int drop(snd_cache_t *c, snd_cache_entry_t *entry, bool notify) {
    if(entry->pins)
        return fail(EBUSY);
    if(snd_mem_free_checked(entry->address))
        return -1;
    uint32_t id = entry->id;
    *entry = (snd_cache_entry_t){0};
    if(notify && c->evicted)
        c->evicted(c->user, id);
    return 0;
}

int snd_cache_alloc(snd_cache_t *c, uint32_t id, uint32_t bytes,
                    bool fixed, uint32_t *address) {
    if(!address || !bytes || bytes > UINT32_MAX - 31)
        return fail(EINVAL);
    if(lookup(c, id))
        return fail(EEXIST);
    if(errno != ENOENT)
        return -1;
    bytes = (bytes + 31) & ~31u;
    for(;;) {
        snd_mem_status_t status;
        if(snd_mem_get_status(&status))
            return -1;
        if(!status.initialized)
            return fail(ENODEV);
        if(bytes > status.pool_size)
            return fail(ENOMEM);
        snd_cache_entry_t *empty = NULL, *oldest = NULL;
        for(size_t i = 0; i < c->count; ++i) {
            snd_cache_entry_t *e = &c->entries[i];
            if(!e->id)
                empty = e;
            else if(!e->fixed && !e->pins && (!oldest || oldest->used > e->used))
                oldest = e;
        }
        if(empty && status.largest_free >= bytes) {
            uint32_t addr = snd_mem_malloc(bytes);
            if(!addr)
                return -1;
            *empty = (snd_cache_entry_t){id, addr, bytes, 1, ++c->clock, fixed};
            *address = addr;
            return 0;
        }
        if(!oldest)
            return fail(ENOMEM);
        if(drop(c, oldest, true))
            return -1;
    }
}

int snd_cache_pin(snd_cache_t *c, uint32_t id, uint32_t *address) {
    if(!address)
        return fail(EINVAL);
    snd_cache_entry_t *e = lookup(c, id);
    if(!e)
        return -1;
    if(e->pins == UINT32_MAX)
        return fail(EOVERFLOW);
    ++e->pins;
    e->used = ++c->clock;
    *address = e->address;
    return 0;
}

int snd_cache_unpin(snd_cache_t *c, uint32_t id) {
    snd_cache_entry_t *e = lookup(c, id);
    if(!e)
        return -1;
    if(!e->pins)
        return fail(EINVAL);
    --e->pins;
    return 0;
}

int snd_cache_free(snd_cache_t *c, uint32_t id) {
    snd_cache_entry_t *e = lookup(c, id);
    return e ? drop(c, e, false) : -1;
}

uint32_t snd_cache_recoverable(const snd_cache_t *c) {
    uint32_t total = 0;
    if(c && c->entries) {
        for(size_t i = 0; i < c->count; ++i) {
            const snd_cache_entry_t *e = &c->entries[i];
            if(!e->fixed && !e->pins)
                total += e->bytes;
        }
    }
    return total;
}

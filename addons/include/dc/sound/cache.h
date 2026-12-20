/* KallistiOS ##version## */
/** \file dc/sound/cache.h
    \brief Caller-owned AICA memory cache. Serialize on one thread.
*/
#ifndef __DC_SOUND_CACHE_H
#define __DC_SOUND_CACHE_H
#include <dc/sound/sound.h>
__BEGIN_DECLS

typedef struct snd_cache_entry {
    uint32_t id, address, bytes, pins;
    uint64_t used;
    bool fixed;
} snd_cache_entry_t;

typedef struct snd_cache {
    snd_cache_entry_t *entries;
    size_t count;
    uint64_t clock;
    void (*evicted)(void *user, uint32_t id);
    void *user;
} snd_cache_t;

/** Initialize with a zeroed entry array and count. The optional notification
    runs synchronously after automatic eviction and may not reenter the cache.
    A new allocation starts pinned and contains unspecified data. An allocation
    attempt may evict entries even if fragmentation prevents eventual success. */
int snd_cache_alloc(snd_cache_t *cache, uint32_t id, uint32_t bytes,
                    bool fixed, uint32_t *address);
int snd_cache_pin(snd_cache_t *cache, uint32_t id, uint32_t *address);
/** Only unpin after every associated device read, write and callback retires.
    Key-off or admission of a stop command is insufficient. */
int snd_cache_unpin(snd_cache_t *cache, uint32_t id);
/** Explicitly release one unpinned allocation, including fixed entries. */
int snd_cache_free(snd_cache_t *cache, uint32_t id);
/** Sum of reclaimable rounded allocations. Fragmentation can limit reuse. */
uint32_t snd_cache_recoverable(const snd_cache_t *cache);
__END_DECLS
#endif

/* KallistiOS ##version##
   Page-sized RAM swap for the kernel block pager. */
#include <kos/vm_lz4.h>
#include <lz4.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

enum { PAGE_BYTES = 4096, CHUNK = 256, SECTORS = PAGE_BYTES / 512 };

typedef struct {
    uint32_t first, bytes;
} slot_t;

struct vm_lz4 {
    kos_blockdev_t device;
    vm_lz4_stats_t stats;
    size_t pages;
    char *arena;
    void *state;
    uint32_t *next;
    uint32_t head;
    char scratch[PAGE_BYTES];
    slot_t slots[];
};

static int fail(int error) {
    errno = error;
    return -1;
}

static uint64_t count_blocks(const kos_blockdev_t *dev) {
    vm_lz4_t *s = dev->dev_data;
    return (uint64_t)s->pages * SECTORS;
}

static int flush(kos_blockdev_t *dev) {
    (void)dev;
    return 0;
}

static int read_blocks(const kos_blockdev_t *dev, uint64_t block, size_t count, void *dst) {
    vm_lz4_t *s = dev->dev_data;
    if(!dst || count != SECTORS || block % SECTORS || block >= count_blocks(dev))
        return fail(EINVAL);
    slot_t slot = s->slots[block / SECTORS];
    if(!slot.bytes)
        return fail(ENOENT);
    uint32_t index = slot.first;
    char *out = slot.bytes == PAGE_BYTES ? dst : s->scratch;
    for(size_t i = 0; i < slot.bytes; i += CHUNK) {
        size_t n = slot.bytes - i;
        memcpy(out + i, s->arena + index * CHUNK, n < CHUNK ? n : CHUNK);
        index = s->next[index];
    }
    if(slot.bytes < PAGE_BYTES &&
       LZ4_decompress_safe(out, dst, slot.bytes, PAGE_BYTES) != PAGE_BYTES)
        return fail(EIO);
    ++s->stats.reads;
    return 0;
}

static size_t charge(size_t bytes) {
    return (bytes + CHUNK - 1) & ~(size_t)(CHUNK - 1);
}

static int write_blocks(const kos_blockdev_t *dev, uint64_t block, size_t count,
                        const void *src) {
    vm_lz4_t *s = dev->dev_data;
    if(!src || count != SECTORS || block % SECTORS || block >= count_blocks(dev))
        return fail(EINVAL);
    slot_t *slot = &s->slots[block / SECTORS];
    /* Keep raw bytes unless compression saves at least one whole chunk. */
    int n = LZ4_compress_fast_extState(s->state, src, s->scratch, PAGE_BYTES,
                                       PAGE_BYTES - CHUNK, 1);
    const char *data = n ? s->scratch : src;
    size_t bytes = n ? (size_t)n : PAGE_BYTES;
    size_t retained = s->stats.used_bytes - charge(slot->bytes);
    if(charge(bytes) > s->stats.capacity - retained)
        return fail(ENOSPC);

    /* Nothing can fail after admission. Recycle the old chain in place,
       then consume at most sixteen chunks, independent of arena size. */
    for(size_t i = 0; i < slot->bytes; i += CHUNK) {
        uint32_t index = slot->first;
        slot->first = s->next[index];
        s->next[index] = s->head;
        s->head = index;
    }
    if(!slot->bytes)
        ++s->stats.stored_pages;
    if(slot->bytes == PAGE_BYTES)
        --s->stats.raw_pages;
    uint32_t *link = &slot->first;
    for(size_t i = 0; i < bytes; i += CHUNK) {
        uint32_t index = s->head;
        s->head = s->next[index];
        *link = index;
        link = &s->next[index];
        size_t left = bytes - i;
        memcpy(s->arena + index * CHUNK, data + i, left < CHUNK ? left : CHUNK);
    }
    *link = UINT32_MAX;
    slot->bytes = bytes;
    if(bytes == PAGE_BYTES)
        ++s->stats.raw_pages;
    s->stats.used_bytes = retained + charge(bytes);
    ++s->stats.writes;
    return 0;
}

vm_lz4_t *vm_lz4_create(size_t pages, size_t capacity) {
    if(!capacity || capacity % CHUNK || !pages ||
       pages > (SIZE_MAX - sizeof(vm_lz4_t)) / sizeof(slot_t) ||
       capacity > UINT32_MAX || pages > SIZE_MAX / PAGE_BYTES) {
        errno = EINVAL;
        return NULL;
    }
    vm_lz4_t *s = calloc(1, sizeof(*s) + pages * sizeof(slot_t));
    if(!s)
        return NULL;
    size_t chunks = capacity / CHUNK;
    s->state = malloc(LZ4_sizeofState());
    s->arena = malloc(capacity);
    s->next = malloc(chunks * sizeof(*s->next));
    if(!s->state || !s->arena || !s->next) {
        vm_lz4_destroy(s);
        errno = ENOMEM;
        return NULL;
    }
    for(size_t i = 0; i < chunks; ++i)
        s->next[i] = i + 1;
    s->next[chunks - 1] = UINT32_MAX;
    s->pages = pages;
    s->stats.capacity = capacity;
    s->device = (kos_blockdev_t){.dev_data = s, .l_block_size = 9,
        .read_blocks = read_blocks, .write_blocks = write_blocks,
        .count_blocks = count_blocks, .flush = flush};
    return s;
}

kos_blockdev_t *vm_lz4_device(vm_lz4_t *s) {
    return s ? &s->device : NULL;
}

int vm_lz4_query(const vm_lz4_t *s, vm_lz4_stats_t *out) {
    if(!s || !out)
        return fail(EINVAL);
    *out = s->stats;
    return 0;
}

void vm_lz4_destroy(vm_lz4_t *s) {
    if(s) {
        free(s->state);
        free(s->arena);
        free(s->next);
        free(s);
    }
}

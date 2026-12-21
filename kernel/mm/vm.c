/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black */
#include <kos/vm.h>
#include <kos/vm_exec.h>
#include <kos/fs.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <kos/cache.h>
#include <kos/irq.h>
#include <kos/mutex.h>
#include <dc/memory.h>
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "vm-internal.h"
#include "vm-file-internal.h"
#include <kos/genwait.h>

struct vm_pin {
    vm_space_t *space;
    vm_region_t *region;
    size_t first, count;
    vm_pin_info_t info;
    vm_phys_run_t runs[];
};

struct vm_fault {
    vm_space_t *space;
    vm_page_t *owner;
    void *backing;
    mmupage_t prepared;
    unsigned vpn;
    vm_fault_info_t info;
};

/* Borrowed unique-live-ASID ownership. Publish/detach under IRQ exclusion. */
static vm_space_t *vm_spaces[256];

int vm_caller(void) {
    uint32_t sr;
    __asm__ volatile("stc sr, %0" : "=r"(sr));
    if(irq_inside_int() || (sr & 0x100000f0u))
        return vm_error(EPERM);
    return 0;
}

static bool vm_size(size_t bytes) {
    return bytes && !(bytes % VM_PAGE_BYTES);
}

static bool vm_range(vm_space_t *s, uintptr_t base, size_t bytes) {
    return vm_size(bytes) && !(base % VM_PAGE_BYTES) && base >= s->base &&
           base - s->base < s->bytes && bytes <= s->bytes - (base - s->base);
}

/* Caller holds the space mutex. Validate before allocation or mutation. */
static vm_region_t *vm_region_range(vm_space_t *s, uintptr_t base, size_t bytes) {
    for(vm_region_t *r = s->regions; r && r->base <= base; r = r->next) {
        if(base - r->base < r->bytes) {
            if(bytes <= r->bytes - (base - r->base))
                return r;
            vm_error(EINVAL);
            return NULL;
        }
    }
    vm_error(ENOENT);
    return NULL;
}

static int vm_map_page(vm_space_t *s, uintptr_t address, vm_page_t *p,
                       vm_prot_t prot) {
    page_prot_t key = prot == VM_READ ? MMU_KERNEL_RDONLY : MMU_KERNEL_RDWR;
    if(s->user)
        key = prot == VM_READ ? MMU_ALL_RDONLY : MMU_ALL_RDWR;
    return mmu_page_map_ex(s->context, address / VM_PAGE_BYTES,
            ((uintptr_t)p->backing & MEM_AREA_CACHE_MASK) / VM_PAGE_BYTES, 1,
            key, MMU_CACHE_BACK, false, true);
}

/* Validated ranges and exclusive context mutation make unmap infallible. */
static void vm_unmap(vm_space_t *s, uintptr_t address, size_t bytes) {
    int result = mmu_page_unmap_ex(s->context, address / VM_PAGE_BYTES,
                                  bytes / VM_PAGE_BYTES);
    assert(result == 0);
    (void)result;
}

static void vm_free_pages(vm_page_t *p, size_t count) {
    for(size_t i = 0; i < count; ++i) {
        free(p[i].backing);
        p[i] = (vm_page_t){0};
    }
}

vm_space_t *vm_space_create(mmucontext_t *context, void *arena, size_t bytes) {
    uintptr_t base = (uintptr_t)arena;
    if(vm_caller() < 0)
        return NULL;
    if(!context || context->asid < 0 || context->asid > 255 ||
       base < VM_PAGE_BYTES || base >= VM_ARENA_END || base % VM_PAGE_BYTES ||
       !vm_size(bytes) || bytes > VM_ARENA_END - base) {
        vm_error(EINVAL);
        return NULL;
    }
    for(size_t i = 0; i < bytes / VM_PAGE_BYTES; ++i) {
        if(mmu_virt_to_phys(context, base / VM_PAGE_BYTES + i) >= 0) {
            vm_error(EEXIST);
            return NULL;
        }
    }
    vm_space_t *s = calloc(1, sizeof(*s));
    if(!s) {
        vm_error(ENOMEM);
        return NULL;
    }
    s->context = context;
    s->base = base;
    s->bytes = bytes;
    if(mutex_init(&s->mutex, MUTEX_TYPE_NORMAL) < 0) {
        int error = errno;
        free(s);
        errno = error;
        return NULL;
    }
    bool occupied;
    {
        irq_disable_scoped();
        occupied = vm_spaces[context->asid] != NULL;
        if(!occupied)
            vm_spaces[context->asid] = s;
    }
    if(occupied) {
        mutex_destroy(&s->mutex);
        free(s);
        vm_error(EEXIST);
        return NULL;
    }
    return s;
}

/* A space owns its frame array. An admitted mapping keeps its unused frames
   reserved so a different prefetch cannot consume its fault capacity. */
static void pool_free(vm_frame_t *frames, size_t count) {
    for(size_t i = 0; i < count; ++i)
        free(frames[i].data);
    free(frames);
}

int vm_space_set_page_pool(vm_space_t *s, size_t count) {
    if(vm_caller() < 0)
        return -1;
    if(!s || count > s->bytes / VM_PAGE_BYTES)
        return vm_error(EINVAL);
    if(mutex_lock(&s->mutex) < 0)
        return -1;
    for(vm_region_t *r = s->regions; r; r = r->next) {
        if(r->file) {
            mutex_unlock(&s->mutex);
            return vm_error(EBUSY);
        }
    }
    vm_frame_t *frames = count ? calloc(count, sizeof(*frames)) : NULL;
    size_t n = 0;
    if(frames) {
        for(; n < count; ++n) {
            frames[n].data = aligned_alloc(VM_PAGE_BYTES, VM_PAGE_BYTES);
            if(!frames[n].data)
                break;
        }
    }
    if(n != count) {
        mutex_unlock(&s->mutex);
        pool_free(frames, n);
        return vm_error(ENOMEM);
    }
    vm_frame_t *old = s->frames;
    size_t previous = s->pager.frames;
    s->frames = frames;
    s->hand = 0;
    s->pager = (vm_pager_stats_t){.frames = count,
        .pool_bytes = count * (VM_PAGE_BYTES + sizeof(*frames))};
    mutex_unlock(&s->mutex);
    pool_free(old, previous);
    return 0;
}

int vm_space_pager_query(vm_space_t *s, vm_pager_stats_t *out) {
    if(vm_caller() < 0)
        return -1;
    if(!s || !out)
        return vm_error(EINVAL);
    if(mutex_lock(&s->mutex) < 0)
        return -1;
    *out = s->pager;
    for(size_t i = 0; i < s->pager.frames; ++i) {
        vm_frame_t *slot = &s->frames[i];
        if(slot->file) {
            if(slot->page == SIZE_MAX)
                ++out->reserved;
            else
                ++out->used;
        }
    }
    mutex_unlock(&s->mutex);
    return 0;
}

int vm_space_destroy(vm_space_t *s) {
    if(vm_caller() < 0)
        return -1;
    if(!s)
        return vm_error(EINVAL);
    if(mutex_lock(&s->mutex) < 0)
        return -1;
    if(s->regions || s->ticket_count || s->pin_count) {
        mutex_unlock(&s->mutex);
        return vm_error(EBUSY);
    }
    mutex_unlock(&s->mutex);
    /* Caller has closed admission and joined even threads awaiting this lock. */
    {
        irq_disable_scoped();
        vm_spaces[s->context->asid] = NULL;
    }
    mutex_destroy(&s->mutex);
    pool_free(s->frames, s->pager.frames);
    free(s);
    return 0;
}

/* Reserve one software entry per touched second-level table. While the
   anchor VPN is present its translation keeps the table live. Eviction of
   that VPN restores the pin instead of dropping an empty table. */
static size_t next_table(size_t vpn) {
    return (vpn / MMU_SUB_PAGES + 1) * MMU_SUB_PAGES;
}

static void pool_unpin_tables(vm_space_t *s, size_t first, size_t end) {
    for(size_t vpn = first; vpn < end; vpn = next_table(vpn))
        mmu_vm_unpin(s->context, vpn);
}

static int pool_pin_tables(vm_space_t *s, uintptr_t base, size_t pages) {
    size_t first = base / VM_PAGE_BYTES;
    for(size_t vpn = first; vpn < first + pages; vpn = next_table(vpn)) {
        if(mmu_vm_pin_table(s->context, vpn) < 0) {
            pool_unpin_tables(s, first, vpn);
            return -1;
        }
    }
    return 0;
}

/* Space locked; publish reservation and optional file ownership together. */
static vm_region_t *vm_reserve_locked(vm_space_t *s, void *requested,
                                      size_t bytes, vm_file_t *file) {
    uintptr_t base = (uintptr_t)requested;
    vm_region_t **link = &s->regions;
    if(!requested) {
        base = s->base;
        while(*link && bytes > (*link)->base - base) {
            base = (*link)->base + (*link)->bytes;
            link = &(*link)->next;
        }
        if(bytes > s->bytes - (base - s->base)) {
            vm_error(ENOMEM);
            return NULL;
        }
    }
    else {
        while(*link && (*link)->base + (*link)->bytes <= base)
            link = &(*link)->next;
        if(*link && (*link)->base < base + bytes) {
            vm_error(file && (*link)->exec ? EINVAL : EEXIST);
            return NULL;
        }
    }
    size_t count = bytes / VM_PAGE_BYTES;
    if(count > (SIZE_MAX - sizeof(vm_region_t)) / sizeof(vm_page_t)) {
        vm_error(file ? EOVERFLOW : ENOMEM);
        return NULL;
    }
    size_t metadata = sizeof(vm_region_t) + count * sizeof(vm_page_t);
    if(file) {
        /* Reserve the complete payload/table envelope before publication. */
        size_t span = VM_PAGE_BYTES * MMU_SUB_PAGES;
        size_t tables = (base + bytes - 1) / span - base / span + 1;
        size_t table_bytes = tables * sizeof(mmusubcontext_t) + sizeof(mmusubcontext_t *);
        if(metadata > SIZE_MAX - sizeof(*file) - VM_PAGE_BYTES) {
            vm_error(EOVERFLOW);
            return NULL;
        }
        size_t fixed = metadata + sizeof(*file) + VM_PAGE_BYTES;
        if(table_bytes > SIZE_MAX - fixed ||
           file->info.resident_limit > (SIZE_MAX - fixed - table_bytes) / VM_PAGE_BYTES) {
            vm_error(EOVERFLOW);
            return NULL;
        }
        if(fixed + table_bytes + file->info.resident_limit * VM_PAGE_BYTES >
           file->info.budget_bytes) {
            vm_error(EAGAIN);
            return NULL;
        }
        file->info.fixed_bytes = fixed;
        file->info.table_reserve_bytes = table_bytes;
        file->info.charged_bytes = fixed + table_bytes;
    }
    vm_region_t *r = calloc(1, sizeof(*r) + count * sizeof(vm_page_t));
    if(!r) {
        vm_error(ENOMEM);
        return NULL;
    }
    if(file && s->frames && pool_pin_tables(s, base, count) < 0) {
        free(r);
        return NULL;
    }
    r->file = file;
    r->base = base;
    r->bytes = bytes;
    r->next = *link;
    *link = r;
    return r;
}

int vm_reserve(vm_space_t *s, void *requested, size_t bytes, void **result) {
    if(vm_caller() < 0)
        return -1;
    if(!s || !result || !vm_size(bytes) ||
       (requested && !vm_range(s, (uintptr_t)requested, bytes)))
        return vm_error(EINVAL);
    if(mutex_lock(&s->mutex) < 0)
        return -1;
    vm_region_t *r = vm_reserve_locked(s, requested, bytes, NULL);
    if(r)
        *result = (void *)r->base;
    mutex_unlock(&s->mutex);
    return r ? 0 : -1;
}

/* Common admission; returns with the space locked on success. */
static vm_region_t *vm_begin(vm_space_t *s, void *address, size_t bytes,
                              unsigned prot, bool check_prot) {
    if(vm_caller() < 0)
        return NULL;
    if(!s || !vm_range(s, (uintptr_t)address, bytes)) {
        vm_error(EINVAL);
        return NULL;
    }
    if(check_prot && prot != VM_READ && prot != VM_READWRITE) {
        vm_error(ENOTSUP);
        return NULL;
    }
    if(mutex_lock(&s->mutex) < 0)
        return NULL;
    vm_region_t *r = vm_region_range(s, (uintptr_t)address, bytes);
    if(r && r->exec) {
        vm_error(EINVAL);
        r = NULL;
    }
    if(r && r->file) {
        vm_error(EBUSY);
        r = NULL;
    }
    if(r) {
        size_t first = ((uintptr_t)address - r->base) / VM_PAGE_BYTES;
        for(size_t i = 0; i < bytes / VM_PAGE_BYTES; ++i) {
            if(r->pages[first + i].ticket || r->pages[first + i].pins) {
                vm_error(EBUSY);
                r = NULL;
                break;
            }
        }
    }
    if(!r)
        mutex_unlock(&s->mutex);
    return r;
}

int vm_commit(vm_space_t *s, void *address, size_t bytes, vm_prot_t prot) {
    vm_region_t *r = vm_begin(s, address, bytes, prot, true);
    if(!r)
        return -1;
    size_t first = ((uintptr_t)address - r->base) / VM_PAGE_BYTES;
    size_t count = bytes / VM_PAGE_BYTES, mapped = 0;
    vm_page_t *pages = r->pages + first;
    for(size_t i = 0; i < count; ++i) {
        if(pages[i].protection) {
            mutex_unlock(&s->mutex);
            return vm_error(EALREADY);
        }
    }
    for(size_t i = 0; i < count; ++i) {
        pages[i].backing = aligned_alloc(VM_PAGE_BYTES, VM_PAGE_BYTES);
        if(!pages[i].backing) {
            errno = ENOMEM;
            goto rollback;
        }
        memset(pages[i].backing, 0, VM_PAGE_BYTES);
        dcache_purge_range((uintptr_t)pages[i].backing, VM_PAGE_BYTES);
    }
    for(; mapped < count; ++mapped) {
        if(vm_map_page(s, (uintptr_t)address + mapped * VM_PAGE_BYTES,
                       &pages[mapped], prot) < 0)
            goto rollback;
    }
    for(size_t i = 0; i < count; ++i)
        pages[i].protection = prot;
    mutex_unlock(&s->mutex);
    return 0;

rollback: {
        int error = errno;
        if(mapped)
            vm_unmap(s, (uintptr_t)address, mapped * VM_PAGE_BYTES);
        vm_free_pages(pages, count);
        mutex_unlock(&s->mutex);
        return vm_error(error);
    }
}

int vm_protect(vm_space_t *s, void *address, size_t bytes, vm_prot_t prot) {
    vm_region_t *r = vm_begin(s, address, bytes, prot, true);
    if(!r)
        return -1;
    size_t first = ((uintptr_t)address - r->base) / VM_PAGE_BYTES;
    size_t count = bytes / VM_PAGE_BYTES;
    vm_page_t *pages = r->pages + first;
    for(size_t i = 0; i < count; ++i) {
        if(!pages[i].protection) {
            mutex_unlock(&s->mutex);
            return vm_error(ENOENT);
        }
    }
    for(size_t i = 0; i < count; ++i) {
        if(pages[i].protection != (unsigned)prot) {
            /* Existing mappings retain their tables: no allocation/failure. */
            int result = vm_map_page(s, (uintptr_t)address + i * VM_PAGE_BYTES,
                                     &pages[i], prot);
            assert(result == 0);
            (void)result;
            pages[i].protection = prot;
        }
    }
    mutex_unlock(&s->mutex);
    return 0;
}

int vm_decommit(vm_space_t *s, void *address, size_t bytes) {
    vm_region_t *r = vm_begin(s, address, bytes, 0, false);
    if(!r)
        return -1;
    vm_unmap(s, (uintptr_t)address, bytes);
    vm_free_pages(r->pages + ((uintptr_t)address - r->base) / VM_PAGE_BYTES,
                   bytes / VM_PAGE_BYTES);
    mutex_unlock(&s->mutex);
    return 0;
}

int vm_release(vm_space_t *s, void *base) {
    if(vm_caller() < 0)
        return -1;
    if(!s || !vm_range(s, (uintptr_t)base, VM_PAGE_BYTES))
        return vm_error(EINVAL);
    if(mutex_lock(&s->mutex) < 0)
        return -1;
    vm_region_t **link = &s->regions;
    while(*link && (*link)->base < (uintptr_t)base)
        link = &(*link)->next;
    vm_region_t *r = *link;
    if(!r || r->base != (uintptr_t)base) {
        mutex_unlock(&s->mutex);
        return vm_error(ENOENT);
    }
    if(r->exec) {
        mutex_unlock(&s->mutex);
        return vm_error(EINVAL);
    }
    if(r->file) {
        mutex_unlock(&s->mutex);
        return vm_error(EBUSY);
    }
    for(size_t i = 0; i < r->bytes / VM_PAGE_BYTES; ++i) {
        if(r->pages[i].ticket || r->pages[i].pins) {
            mutex_unlock(&s->mutex);
            return vm_error(EBUSY);
        }
    }
    vm_unmap(s, r->base, r->bytes);
    vm_free_pages(r->pages, r->bytes / VM_PAGE_BYTES);
    *link = r->next;
    free(r);
    mutex_unlock(&s->mutex);
    return 0;
}

static vm_state_t vm_page_state(const vm_page_t *p) {
    if(p->ticket && p->ticket->info.kind == VM_FAULT_GUARD &&
       p->ticket->info.state == VM_FAULT_ARMED)
        return VM_GUARDED;
    return p->protection ? VM_COMMITTED : VM_RESERVED;
}

int vm_query(vm_space_t *s, const void *address, vm_info_t *result) {
    uintptr_t addr = (uintptr_t)address;
    if(vm_caller() < 0)
        return -1;
    if(!s || !result || addr < s->base || addr - s->base >= s->bytes)
        return vm_error(EINVAL);
    if(mutex_lock(&s->mutex) < 0)
        return -1;
retry: ;
    uint32_t sequence;
    {
        irq_disable_scoped();
        sequence = s->sequence;
    }
    uintptr_t begin = s->base;
    vm_region_t *r = s->regions;
    while(r && r->base + r->bytes <= addr) {
        begin = r->base + r->bytes;
        r = r->next;
    }
    vm_info_t info = {0};
    if(!r || addr < r->base) {
        info.state = VM_FREE;
        info.run_base = (void *)begin;
        info.run_size = (r ? r->base : s->base + s->bytes) - begin;
    }
    else {
        if(r->exec) {
            mutex_unlock(&s->mutex);
            return vm_error(EINVAL);
        }
        size_t first = (addr - r->base) / VM_PAGE_BYTES;
        size_t end = first + 1, count = r->bytes / VM_PAGE_BYTES;
        unsigned prot = r->pages[first].protection;
        vm_state_t state = vm_page_state(&r->pages[first]);
        while(first && r->pages[first - 1].protection == prot &&
              vm_page_state(&r->pages[first - 1]) == state)
            --first;
        while(end < count && r->pages[end].protection == prot &&
              vm_page_state(&r->pages[end]) == state)
            ++end;
        info.region_base = (void *)r->base;
        info.region_size = r->bytes;
        info.run_base = (void *)(r->base + first * VM_PAGE_BYTES);
        info.run_size = (end - first) * VM_PAGE_BYTES;
        info.state = state;
        info.protection = prot;
    }
    {
        irq_disable_scoped();
        /* Only already-armed pages can resolve while this mutex is held.
           There are fewer than 2^19 pages: sequence cannot wrap a whole 2^32
           during this scan. Avoid a page-count-sized IRQ exclusion. */
        if(sequence != s->sequence)
            goto retry;
        *result = info;
    }
    mutex_unlock(&s->mutex);
    return 0;
}

int vm_fault_arm(vm_space_t *s, void *address, vm_fault_kind_t kind,
                 vm_prot_t prot, vm_fault_t **result) {
    if(vm_caller() < 0)
        return -1;
    if(!result || (kind != VM_FAULT_ZERO_COMMIT && kind != VM_FAULT_GUARD))
        return vm_error(EINVAL);
    vm_region_t *r = vm_begin(s, address, VM_PAGE_BYTES, prot, true);
    if(!r)
        return -1;
    vm_page_t *p = &r->pages[((uintptr_t)address - r->base) / VM_PAGE_BYTES];
    int error;
    if((kind == VM_FAULT_ZERO_COMMIT) != (p->protection == 0)) {
        error = EALREADY;
        goto fail_state;
    }
    if(kind == VM_FAULT_GUARD && p->protection != (unsigned)prot) {
        error = EINVAL;
        goto fail_state;
    }
    if(s->generation == UINT64_MAX) {
        error = EOVERFLOW;
        goto fail_state;
    }
    unsigned vpn = (uintptr_t)address / VM_PAGE_BYTES;
    unsigned top = vpn / MMU_SUB_PAGES;
    vm_fault_table_t *table = s->faults[top];
    vm_fault_t *t = calloc(1, sizeof(*t));
    if(!t) {
        error = ENOMEM;
        goto fail_state;
    }
    t->backing = p->backing;
    if(kind == VM_FAULT_ZERO_COMMIT) {
        t->backing = aligned_alloc(VM_PAGE_BYTES, VM_PAGE_BYTES);
        if(!t->backing) goto fail_ticket;
        memset(t->backing, 0, VM_PAGE_BYTES);
        dcache_purge_range((uintptr_t)t->backing, VM_PAGE_BYTES);
    }
    if(!table) {
        table = calloc(1, sizeof(*table));
        if(!table) goto fail_ticket;
    }
    if(mmu_vm_prepare(s->context, vpn,
            ((uintptr_t)t->backing & MEM_AREA_CACHE_MASK) / VM_PAGE_BYTES,
            prot == VM_READ ? MMU_KERNEL_RDONLY : MMU_KERNEL_RDWR,
            &t->prepared) < 0)
        goto fail_ticket;

    /* Preparation succeeded; the remaining transition cannot allocate/fail.
       All affected raw-pointer users are quiescent before admission. */
    t->space = s;
    t->owner = p;
    t->vpn = vpn;
    t->info.page = address;
    t->info.kind = kind;
    t->info.protection = prot;
    t->info.generation = ++s->generation;
    t->info.state = VM_FAULT_ARMED;
    mmu_vm_hide(s->context, vpn);
    {
        irq_disable_scoped();
        s->faults[top] = table;
        table->tickets[vpn % MMU_SUB_PAGES] = t;
        ++table->count;
        ++s->ticket_count;
        p->ticket = t;
    }
    *result = t;
    mutex_unlock(&s->mutex);
    return 0;

fail_ticket:
    if(table != s->faults[top]) free(table);
    if(kind == VM_FAULT_ZERO_COMMIT) free(t->backing);
    free(t);
    error = ENOMEM;
fail_state:
    mutex_unlock(&s->mutex);
    return vm_error(error);
}

int vm_fault_query(vm_fault_t *t, vm_fault_info_t *result) {
    if(vm_caller() < 0)
        return -1;
    if(!t || !result)
        return vm_error(EINVAL);
    vm_space_t *s = t->space;
    if(mutex_lock(&s->mutex) < 0)
        return -1;
    {
        irq_disable_scoped();
        *result = t->info;
    }
    mutex_unlock(&s->mutex);
    return 0;
}

int vm_fault_release(vm_fault_t *t) {
    if(vm_caller() < 0)
        return -1;
    if(!t)
        return vm_error(EINVAL);
    /* R2: caller has closed ticket admission and joined all other handle/API
       users, including mutex waiters, separately from affected page users. */
    vm_space_t *s = t->space;
    if(mutex_lock(&s->mutex) < 0)
        return -1;
    unsigned top = t->vpn / MMU_SUB_PAGES;
    vm_fault_table_t *table = s->faults[top];
    bool unused = t->info.state == VM_FAULT_ARMED;
    {
        irq_disable_scoped();
        table->tickets[t->vpn % MMU_SUB_PAGES] = NULL;
        t->owner->ticket = NULL;
        --table->count;
        --s->ticket_count;
        if(!table->count) s->faults[top] = NULL;
        if(unused && t->info.kind == VM_FAULT_GUARD)
            s->context->sub[top]->page[t->vpn % MMU_SUB_PAGES] = t->prepared;
    }
    if(unused && t->info.kind == VM_FAULT_ZERO_COMMIT)
        mmu_vm_hide(s->context, t->vpn);
    mmu_vm_unpin(s->context, t->vpn);
    if(unused && t->info.kind == VM_FAULT_ZERO_COMMIT) free(t->backing);
    if(!table->count) free(table);
    free(t);
    mutex_unlock(&s->mutex);
    return 0;
}

mmupage_t *vm_fault_resolve(mmucontext_t *c, irq_t event,
                          const irq_context_t *frame, uint32_t address,
                          uint32_t fault_pteh, uint32_t control,
                          uintptr_t carrier) {
    /* Raw sentinel check must precede any logical stack conversion. No stack
       discovery/provider/TLS callback: valid direct extent is caller-owned. */
    if((event != EXC_DTLB_MISS_READ && event != EXC_DTLB_MISS_WRITE) ||
       !c || c != mmu_cxt_current || c->asid < 0 || c->asid > 255 || !(control & 1) ||
       (fault_pteh & 255) != (unsigned)c->asid ||
       (frame->sr & 0x700000f0u) != 0x40000000u ||
       frame->r[15] >= UINT32_MAX - 127u ||
       !vm_direct(frame->pc) || !vm_direct(frame->r[15]) ||
       (frame->pc & 1) || (frame->r[15] & 3))
        return NULL;
    vm_space_t *s = vm_spaces[c->asid];
    if(!s || s->context != c || address < s->base || address - s->base >= s->bytes)
        return NULL;
    unsigned vpn = address / VM_PAGE_BYTES;
    vm_fault_table_t *table = s->faults[vpn / MMU_SUB_PAGES];
    vm_fault_t *t = table ? table->tickets[vpn % MMU_SUB_PAGES] : NULL;
    if(!t || t->info.state != VM_FAULT_ARMED ||
       (event == EXC_DTLB_MISS_WRITE && t->info.protection != VM_READWRITE))
        return NULL;
    mmusubcontext_t *sub = c->sub[vpn / MMU_SUB_PAGES];
    mmupage_t *pte = sub ? &sub->page[vpn % MMU_SUB_PAGES] : NULL;
    if(!pte || pte->valid || !(pte->blank & MMU_VM_PIN) ||
       !t->prepared.valid || !(t->prepared.ptel & 0x100))
        return NULL; /* No state progress / prepared publication possible. */

    vm_fault_snapshot_t *snap = &t->info.snapshot;
    snap->event = event;
    snap->address = address;
    snap->pteh = fault_pteh;
    snap->mmucr = control;
    snap->pc = frame->pc;
    snap->sr = frame->sr;
    snap->sp = frame->r[15];
    snap->table = (uintptr_t)c;
    snap->carrier = carrier;
    snap->asid = c->asid;
    snap->access = event == EXC_DTLB_MISS_WRITE ? VM_FAULT_WRITE : VM_FAULT_READ_OR_FETCH;
    snap->classification = VM_FAULT_MANAGED;
    snap->outcome = VM_FAULT_RETRY;
    *pte = t->prepared;
    t->owner->backing = t->backing;
    t->owner->protection = t->info.protection;
    t->info.snapshot_valid = true;
    t->info.state = VM_FAULT_RESOLVED;
    ++s->sequence;
    return pte;
}

/* Byte-range admission is deliberately separate from page-aligned mutations.
   The category scans give tickets precedence over holes/protection errors. */
int vm_pin_acquire(vm_space_t *s, const void *address, size_t bytes,
                   vm_pin_access_t access, vm_pin_t **result) {
    uintptr_t base = (uintptr_t)address;
    if(vm_caller() < 0)
        return -1;
    if(!s || !result || !base || !bytes)
        return vm_error(EINVAL);
    if(bytes > UINTPTR_MAX - base)
        return vm_error(EOVERFLOW);
    if(base < s->base || base - s->base >= s->bytes ||
       bytes > s->bytes - (base - s->base))
        return vm_error(EINVAL);
    if(access != VM_PIN_READ && access != VM_PIN_WRITE &&
       access != VM_PIN_READWRITE)
        return vm_error(ENOTSUP);
    if(mutex_lock(&s->mutex) < 0)
        return -1;
    vm_region_t *r = vm_region_range(s, base, bytes);
    if(!r) {
        mutex_unlock(&s->mutex);
        return -1;
    }
    if(r->exec) {
        mutex_unlock(&s->mutex);
        return vm_error(EINVAL);
    }
    size_t first = (base - r->base) / VM_PAGE_BYTES;
    size_t last = (base - r->base + bytes - 1) / VM_PAGE_BYTES;
    size_t count = last - first + 1;
    vm_page_t *pages = r->pages + first;
    int error = 0;
    if(r->file && (r->file->window || r->file->syncing)) {
        error = EBUSY;
        goto fail;
    }
    /* Resolution leaves the ticket pointer installed. Once this scan passes,
       no exception can change these pages; arm/release share this mutex. */
    for(size_t i = 0; i < count; ++i) {
        if(pages[i].ticket) { error = EBUSY; goto fail; }
    }
    for(size_t i = 0; i < count; ++i) {
        if(!pages[i].backing || !pages[i].protection) {
            error = ENOENT;
            goto fail;
        }
    }
    if(access & VM_PIN_WRITE) {
        if(r->file) { error = EACCES; goto fail; }
        for(size_t i = 0; i < count; ++i) {
            if(pages[i].protection != VM_READWRITE) {
                error = EACCES;
                goto fail;
            }
        }
    }
    if(count > (SIZE_MAX - sizeof(vm_pin_t)) / sizeof(vm_phys_run_t) ||
       s->pin_count == UINT32_MAX) {
        error = EOVERFLOW;
        goto fail;
    }
    for(size_t i = 0; i < count; ++i) {
        if(pages[i].pins == UINT32_MAX) { error = EOVERFLOW; goto fail; }
    }
    vm_pin_t *p = malloc(sizeof(*p) + count * sizeof(*p->runs));
    if(!p) { error = ENOMEM; goto fail; }
    p->space = s;
    p->region = r;
    p->first = first;
    p->count = count;
    p->info = (vm_pin_info_t){.address = address, .bytes = bytes,
        .access = access, .context = s->context, .asid = s->context->asid};
    size_t offset = 0;
    for(size_t i = 0; i < count; ++i) {
        size_t edge = i ? 0 : base % VM_PAGE_BYTES;
        size_t length = VM_PAGE_BYTES - edge;
        if(length > bytes - offset) length = bytes - offset;
        uintptr_t physical = ((uintptr_t)pages[i].backing & MEM_AREA_CACHE_MASK) + edge;
        vm_phys_run_t *prev = p->info.run_count ? &p->runs[p->info.run_count - 1] : NULL;
        if(prev && prev->bytes <= UINTPTR_MAX - prev->physical &&
           prev->physical + prev->bytes == physical &&
           prev->offset + prev->bytes == offset) {
            prev->bytes += length;
        }
        else {
            p->runs[p->info.run_count++] = (vm_phys_run_t){physical, offset, length};
        }
        offset += length;
    }
    /* Nothing after this point can fail. Publish the complete independent lease. */
    for(size_t i = 0; i < count; ++i) ++pages[i].pins;
    ++s->pin_count;
    *result = p;
    mutex_unlock(&s->mutex);
    return 0;
fail:
    mutex_unlock(&s->mutex);
    return vm_error(error);
}

int vm_pin_query(vm_pin_t *p, vm_pin_info_t *result) {
    if(vm_caller() < 0)
        return -1;
    if(!p || !result)
        return vm_error(EINVAL);
    if(mutex_lock(&p->space->mutex) < 0)
        return -1;
    *result = p->info;
    mutex_unlock(&p->space->mutex);
    return 0;
}

int vm_pin_runs(vm_pin_t *p, size_t first, vm_phys_run_t *runs,
                size_t capacity, size_t *written) {
    if(vm_caller() < 0)
        return -1;
    if(!p || !written || (capacity && !runs))
        return vm_error(EINVAL);
    if(capacity > SIZE_MAX / sizeof(*runs))
        return vm_error(EOVERFLOW);
    if(mutex_lock(&p->space->mutex) < 0)
        return -1;
    if(first > p->info.run_count) {
        mutex_unlock(&p->space->mutex);
        return vm_error(EINVAL);
    }
    size_t count = p->info.run_count - first;
    if(count > capacity) count = capacity;
    if(count) memcpy(runs, p->runs + first, count * sizeof(*runs));
    *written = count;
    mutex_unlock(&p->space->mutex);
    return 0;
}

int vm_pin_release(vm_pin_t *p) {
    if(vm_caller() < 0)
        return -1;
    if(!p)
        return vm_error(EINVAL);
    /* Owner has closed admission and joined handle/API waiters AND consumers.
       The mutex cannot establish that protocol or detect stale handles. */
    vm_space_t *s = p->space;
    if(mutex_lock(&s->mutex) < 0)
        return -1;
    for(size_t i = 0; i < p->count; ++i)
        --p->region->pages[p->first + i].pins;
    --s->pin_count;
    mutex_unlock(&s->mutex);
    free(p);
    return 0;
}

/* Both providers use the same reservation, charge and replacement rules. */
static int vm_open_source(vm_space_t *s, const char *path, file_t *source,
                          kos_blockdev_t *dev,
                          bool swap, const vm_file_options_t *options,
                          vm_file_t **result) {
    if(vm_caller() < 0)
        return -1;
    if(!s || (!path && !source && !dev) || !options || !result || !options->bytes ||
       !options->resident_limit)
        return vm_error(EINVAL);
    vm_file_options_t o = *options;
    if(o.bytes > SIZE_MAX - (VM_PAGE_BYTES - 1) ||
       o.offset > UINT64_MAX - o.bytes || (!dev && o.offset + o.bytes > INT32_MAX))
        return vm_error(EOVERFLOW);
    if(dev) {
        if(dev->l_block_size != 9 || !dev->read_blocks || !dev->write_blocks ||
           !dev->count_blocks || !dev->flush)
            return vm_error(ENOTSUP);
        if(((o.offset | o.bytes) & (VM_PAGE_BYTES - 1)) ||
           (o.offset + o.bytes) / 512 > dev->count_blocks(dev))
            return vm_error(EINVAL);
    }
    size_t rounded = (o.bytes + VM_PAGE_BYTES - 1) & ~(size_t)(VM_PAGE_BYTES - 1);
    size_t pages = rounded / VM_PAGE_BYTES;
    if(pages > (SIZE_MAX - sizeof(vm_region_t)) / sizeof(vm_page_t))
        return vm_error(EOVERFLOW);
    if((o.requested && !vm_range(s, (uintptr_t)o.requested, rounded)) ||
       o.resident_limit > pages)
        return vm_error(EINVAL);
    if(o.requested) {
        if(mutex_lock(&s->mutex) < 0)
            return -1;
        bool exec_overlap = false;
        for(vm_region_t *r = s->regions; r; r = r->next) {
            if(r->exec && (uintptr_t)o.requested < r->base + r->bytes &&
               r->base < (uintptr_t)o.requested + rounded)
                exec_overlap = true;
        }
        mutex_unlock(&s->mutex);
        if(exec_overlap)
            return vm_error(EINVAL);
    }
    vm_file_t *f = calloc(1, sizeof(*f));
    if(!f)
        return vm_error(ENOMEM);
    f->space = s;
    f->device = dev;
    f->swap = swap;
    if(!dev) {
        if(source) {
            f->fd = *source;
            *source = FILEHND_INVALID;
        }
        else
            f->fd = fs_open(path, O_RDONLY);
        if(f->fd == FILEHND_INVALID) {
            int error = errno;
            free(f);
            return vm_error(error);
        }
        struct stat st;
        if(fs_fstat(f->fd, &st) < 0)
            goto fail;
        if(!S_ISREG(st.st_mode)) {
            errno = ENOTSUP;
            goto fail;
        }
        if(st.st_size < 0) {
            errno = EINVAL;
            goto fail;
        }
        if((uint64_t)st.st_size > INT32_MAX) {
            errno = EOVERFLOW;
            goto fail;
        }
        int64_t total = fs_total64(f->fd);
        if(total < 0)
            goto fail;
        if(total != st.st_size) {
            errno = EIO;
            goto fail;
        }
        if(o.offset + o.bytes > (uint64_t)total) {
            errno = EINVAL;
            goto fail;
        }
    }
    f->info = (vm_file_info_t){.offset = o.offset, .bytes = o.bytes,
        .pages = pages, .resident_limit = o.resident_limit,
        .budget_bytes = o.budget_bytes};
    f->staging = aligned_alloc(VM_PAGE_BYTES, VM_PAGE_BYTES);
    if(!f->staging) {
        errno = ENOMEM;
        goto fail;
    }
    if(mutex_lock(&s->mutex) < 0)
        goto fail;
    if(s->frames && o.resident_limit > s->pager.frames)
        errno = EAGAIN;
    else
        f->region = vm_reserve_locked(s, o.requested, rounded, f);
    if(f->region) {
        f->info.address = (const void *)f->region->base;
        *result = f;
    }
    mutex_unlock(&s->mutex);
    if(f->region)
        return 0;
fail: {
        int error = errno;
        /* Eligible private fd + normal untimed lock: close reaches detach.
           Backend failure consumes too. Never retry a possibly reused number. */
        if(!dev)
            fs_close(f->fd);
        free(f->staging);
        free(f);
        return vm_error(error);
    }
}

int vm_file_open(vm_space_t *s, const char *path,
                 const vm_file_options_t *options, vm_file_t **result) {
    return vm_open_source(s, path, NULL, NULL, false, options, result);
}

int vm_file_open_image(vm_space_t *s, file_t *source,
                       const vm_file_options_t *options, vm_file_t **result) {
    return vm_open_source(s, NULL, source, NULL, false, options, result);
}

int vm_file_open_blockdev(vm_space_t *s, kos_blockdev_t *dev,
                          const vm_file_options_t *options,
                          vm_backing_mode_t mode, vm_file_t **result) {
    if(mode != VM_BACKING_SWAP && mode != VM_BACKING_WRITEBACK)
        return vm_error(EINVAL);
    return vm_open_source(s, NULL, NULL, dev, mode == VM_BACKING_SWAP, options, result);
}

static uint64_t page_sector(vm_file_t *f, size_t page) {
    return f->info.offset / 512 + page * (VM_PAGE_BYTES / 512);
}

int vm_file_query(vm_file_t *f, vm_file_info_t *result) {
    if(vm_caller() < 0)
        return -1;
    if(!f || !result)
        return vm_error(EINVAL);
    if(mutex_lock(&f->space->mutex) < 0)
        return -1;
    *result = f->info;
    mutex_unlock(&f->space->mutex);
    return 0;
}

static size_t vm_file_valid_bytes(vm_file_t *f, size_t page) {
    size_t bytes = f->info.bytes - page * VM_PAGE_BYTES;
    return bytes < VM_PAGE_BYTES ? bytes : VM_PAGE_BYTES;
}

int vm_file_page_query(vm_file_t *f, size_t page, vm_file_page_info_t *result) {
    if(vm_caller() < 0)
        return -1;
    if(!f || !result || page >= f->info.pages)
        return vm_error(EINVAL);
    if(mutex_lock(&f->space->mutex) < 0)
        return -1;
    vm_file_page_state_t state = VM_FILE_ABSENT;
    if(f->info.loading_pages && f->loading_page == page)
        state = VM_FILE_LOADING;
    else if(f->region->pages[page].protection)
        state = VM_FILE_READY;
    *result = (vm_file_page_info_t){state, vm_file_valid_bytes(f, page)};
    mutex_unlock(&f->space->mutex);
    return 0;
}

void vm_demand_error(vm_file_t *f, int error) {
    irq_disable_scoped();
    if(f->demand_uses && !f->demand_error)
        f->demand_error = error ? error : EIO;
}
static int demand_error_value(vm_file_t *f) {
    irq_disable_scoped();
    return f->demand_error;
}
static void demand_complete(vm_file_t *f) {
    /* Called with IRQs excluded, after any loading claim has retired. */
    if(!f->demand_uses)
        return;
    ++f->demand_generation;
    genwait_wake_all(&f->demand_generation);
}
/* Called with space locked. Count each reserved/ready/loading page once. */
bool vm_file_page_occupied(vm_file_t *f, size_t page) {
    vm_page_t *p = &f->region->pages[page];
    return p->protection || p->demand_refs ||
           (f->info.loading_pages && f->loading_page == page);
}

static size_t demand_occupied(vm_file_t *f) {
    size_t occupied = 0;
    for(size_t i = 0; i < f->info.pages; ++i)
        if(vm_file_page_occupied(f, i))
            ++occupied;
    return occupied;
}

/* Only pooled views grant permission to reclaim across mappings. Never
   initiate storage I/O to meet pressure on a different mapping. */
static bool pool_idle(vm_frame_t *slot) {
    vm_file_t *f = slot->file;
    return f && !f->demand_uses && !f->job && !f->syncing && !f->info.loading_pages &&
           !f->region->pages[slot->page].dirty && !vm_file_page_busy(f, slot->page);
}

static vm_frame_t *pool_find(vm_file_t *f, size_t page) {
    vm_space_t *s = f->space;
    for(size_t i = 0; i < s->pager.frames; ++i)
        if(s->frames[i].file == f && s->frames[i].page == page)
            return &s->frames[i];
    return NULL;
}

static void pool_release(vm_file_t *f, size_t page) {
    vm_frame_t *slot = pool_find(f, page);
    assert(slot);
    slot->page = SIZE_MAX;
    slot->recent = false;
    if(!f->demand_uses)
        slot->file = NULL;
}

/* Reserve the full mapping limit once, including any existing residents.
   Check feasibility before taking the carrier slot or retiring a mapping. */
bool vm_pool_can_admit(vm_file_t *f) {
    vm_space_t *s = f->space;
    if(!s->frames || f->demand_uses)
        return true;
    size_t available = 0;
    for(size_t i = 0; i < s->pager.frames; ++i) {
        vm_frame_t *slot = &s->frames[i];
        if(!slot->file || slot->file == f || pool_idle(slot))
            ++available;
    }
    return available >= f->info.resident_limit;
}

/* Clock second chance uses observed software accesses. SH-4 hits in an
   existing translation are invisible to this policy. */
static vm_frame_t *pool_claim(vm_file_t *f) {
    vm_space_t *s = f->space;
    size_t count = s->pager.frames;
    for(size_t i = 0; i < count; ++i)
        if(!s->frames[i].file)
            return &s->frames[i];
    for(size_t i = 0; i < 2 * count; ++i) {
        vm_frame_t *slot = &s->frames[s->hand];
        s->hand = (s->hand + 1) % count;
        if(slot->file == f || !pool_idle(slot))
            continue;
        if(slot->recent) {
            slot->recent = false;
            continue;
        }
        vm_file_evict_locked(slot->file, slot->page);
        ++s->pager.reclaims;
        return slot;
    }
    return NULL;
}

void vm_pool_admit(vm_file_t *f) {
    if(!f->space->frames || f->demand_uses != 1)
        return;
    size_t n = f->info.resident_pages + f->info.loading_pages;
    while(n++ < f->info.resident_limit) {
        vm_frame_t *slot = pool_claim(f);
        assert(slot);
        slot->file = f;
        slot->page = SIZE_MAX;
    }
}

void vm_pool_end(vm_file_t *f) {
    vm_space_t *s = f->space;
    if(f->demand_uses)
        return;
    for(size_t i = 0; i < s->pager.frames; ++i)
        if(s->frames[i].file == f && s->frames[i].page == SIZE_MAX)
            s->frames[i].file = NULL;
}

int vm_file_prefetch(vm_file_t *f, size_t page) {
    return vm_file_load(f, page, NULL, NULL, false);
}

static void file_unmap(vm_file_t *f, size_t page) {
    size_t vpn = f->region->base / VM_PAGE_BYTES + page;
    if(f->space->frames && (!page || !(vpn % MMU_SUB_PAGES)))
        mmu_vm_hide(f->space->context, vpn);
    else
        vm_unmap(f->space, vpn * VM_PAGE_BYTES, VM_PAGE_BYTES);
}

/* The job owns this mapping. Retain every page in the requested run,
   plus pinned and dirty data. Never start unrelated writes from read-ahead. */
static int make_read_room(vm_file_t *f) {
    for(size_t i = 0; i < f->info.pages; ++i) {
        vm_page_t *p = &f->region->pages[i];
        if(i >= f->read_first && i - f->read_first < f->read_count)
            continue;
        if(p->protection && !p->dirty && !vm_file_page_busy(f, i)) {
            vm_file_evict_locked(f, i);
            return 0;
        }
    }
    return EAGAIN;
}

int vm_file_load(vm_file_t *f, size_t page, struct vm_demand *reader,
                 vm_file_job_t *job, bool checked) {
    if(vm_caller() < 0)
        return -1;
    if(!f || page >= f->info.pages)
        return vm_error(EINVAL);
    vm_space_t *s = f->space;
    if(mutex_lock(&s->mutex) < 0)
        return -1;
    int error = demand_error_value(f);
    if(!error) {
        if(f->info.cancelled)
            error = ECANCELED;
        else if(f->job != job || f->syncing || f->info.loading_pages ||
                (f->window && f->window != reader))
            error = EBUSY;
        else if(f->region->pages[page].protection) {
            if(s->frames)
                pool_find(f, page)->recent = true;
            mutex_unlock(&s->mutex);
            return 0;
        }
        else if(!f->region->pages[page].demand_refs) {
            size_t occupied = f->demand_uses && !f->window ?
                              demand_occupied(f) : f->info.resident_pages;
            if(occupied >= f->info.resident_limit)
                error = job ? make_read_room(f) : EAGAIN;
        }
    }
    vm_frame_t *slot = NULL;
    if(!error && s->frames) {
        slot = f->demand_uses ? pool_find(f, SIZE_MAX) : pool_claim(f);
        if(!slot)
            error = EAGAIN;
    }
    if(!error) {
        irq_disable_scoped();
        error = f->demand_error;
        if(!error) {
            if(slot) {
                slot->file = f;
                slot->page = page;
                slot->recent = reader != NULL;
            }
            f->loading_page = page;
            f->info.loading_pages = 1;
            f->info.charged_bytes += VM_PAGE_BYTES;
        }
    }
    mutex_unlock(&s->mutex);
    if(error)
        return vm_error(error);

    vm_page_t candidate = {0};
    candidate.backing = slot ? slot->data : aligned_alloc(VM_PAGE_BYTES, VM_PAGE_BYTES);
    if(!candidate.backing)
        error = ENOMEM;
    else if(f->device) {
        candidate.stored = f->region->pages[page].stored;
        if(f->swap && !candidate.stored)
            memset(candidate.backing, 0, VM_PAGE_BYTES);
        else if(f->device->read_blocks(f->device, page_sector(f, page),
                                       VM_PAGE_BYTES / 512, f->staging))
            error = errno ? errno : EIO;
        else
            memcpy(candidate.backing, f->staging, VM_PAGE_BYTES);
        if(!error)
            dcache_purge_range((uintptr_t)candidate.backing, VM_PAGE_BYTES);
    }
    else {
        memset(candidate.backing, 0, VM_PAGE_BYTES);
        off_t offset = (off_t)(f->info.offset + page * VM_PAGE_BYTES);
        off_t position = fs_seek(f->fd, offset, SEEK_SET);
        if(position < 0)
            error = errno;
        else if(position != offset)
            error = EIO;
        else {
            size_t bytes = vm_file_valid_bytes(f, page);
            ssize_t read_bytes = fs_read(f->fd, f->staging, bytes);
            if(read_bytes < 0)
                error = errno;
            else if((size_t)read_bytes != bytes)
                error = EIO;
            else {
                memcpy(candidate.backing, f->staging, bytes);
                dcache_purge_range((uintptr_t)candidate.backing, VM_PAGE_BYTES);
            }
        }
    }
    if(error && !checked)
        vm_demand_error(f, error);
    /* The normal untimed mutex cannot fail under the live-owner/no-foreign-
       error-wake contract. The active claim survives all unlocked cleanup. */
    int locked = mutex_lock(&s->mutex);
    assert(locked == 0);
    (void)locked;
    int retained_error = demand_error_value(f);
    if(retained_error)
        error = retained_error;
    else if(f->info.cancelled)
        error = ECANCELED;
    bool mapped = false;
    if(!error) {
        if(vm_map_page(s, f->region->base + page * VM_PAGE_BYTES,
                       &candidate, VM_READ) < 0)
            error = errno;
        else {
            mapped = true;
            /* SH-4 has no NX bit. A recycled user page may be fetched. */
            if(s->user)
                icache_inval_range(f->region->base + page * VM_PAGE_BYTES, VM_PAGE_BYTES);
        }
    }
    if(!error) {
        irq_disable_scoped();
        error = f->demand_error;
        if(!error) {
            candidate.protection = VM_READ;
            candidate.demand_refs = f->region->pages[page].demand_refs;
            f->region->pages[page] = candidate;
            ++f->info.resident_pages;
            ++s->pager.loads;
        }
    }
    if(error) {
        /* A concurrent profile/retry failure may arrive while map allocates.
           Retire any unpublished mapping before candidate backing is freed. */
        if(mapped)
            file_unmap(f, page);
        if(!checked)
            vm_demand_error(f, error);
        ++s->pager.load_errors;
        if(slot)
            pool_release(f, page);
        else
            free(candidate.backing);
        f->info.charged_bytes -= VM_PAGE_BYTES;
    }
    /* No operation can still access unpublished backing once LOADING clears. */
    {
        irq_disable_scoped();
        f->info.loading_pages = 0;
        demand_complete(f);
    }
    mutex_unlock(&s->mutex);
    return error ? vm_error(error) : 0;
}

/* Called with the VM space locked. */
bool vm_file_page_busy(vm_file_t *f, size_t page) {
    vm_page_t *p = &f->region->pages[page];
    return p->pins ||
           p->demand_refs ||
           (f->info.loading_pages && f->loading_page == page);
}

int vm_file_dirty_locked(vm_file_t *f, size_t page) {
    vm_page_t *p = &f->region->pages[page];
    if(!f->device || !p->backing)
        return vm_error(EACCES);
    if(vm_map_page(f->space, f->region->base + page * VM_PAGE_BYTES,
                   p, VM_READWRITE) < 0)
        return -1;
    p->protection = VM_READWRITE;
    p->dirty = true;
    return 0;
}

/* Remapping retires the cached writable alias before the P1 copy. The
   syncing claim protects the device, staging page and region while unlocked. */
int vm_file_writeback_locked(vm_file_t *f, size_t page) {
    vm_page_t *p = &f->region->pages[page];
    if(!p->dirty)
        return 0;
    if(p->pins || f->syncing || f->info.loading_pages)
        return vm_error(EBUSY);
    if(vm_map_page(f->space, f->region->base + page * VM_PAGE_BYTES,
                   p, VM_READ) < 0)
        return -1;
    p->protection = VM_READ;
    f->syncing = true;
    mutex_unlock(&f->space->mutex);
    memcpy(f->staging, p->backing, VM_PAGE_BYTES);
    kos_blockdev_t *dev = f->device;
    int error = 0;
    if(dev->write_blocks(dev, page_sector(f, page), VM_PAGE_BYTES / 512,
                         f->staging) || dev->flush(dev))
        error = errno ? errno : EIO;
    int locked = mutex_lock(&f->space->mutex);
    assert(locked == 0);
    (void)locked;
    f->syncing = false;
    if(error)
        return vm_error(error);
    ++f->space->pager.writebacks;
    p->dirty = false;
    p->stored = true;
    return 0;
}

int vm_file_sync(vm_file_t *f) {
    if(vm_caller() < 0)
        return -1;
    if(!f || !f->device)
        return vm_error(EINVAL);
    vm_space_t *s = f->space;
    if(mutex_lock(&s->mutex) < 0)
        return -1;
    int error = 0;
    if(f->job || f->syncing || f->info.loading_pages || f->demand_uses)
        error = EBUSY;
    for(size_t i = 0; !error && i < f->info.pages; ++i)
        if(vm_file_writeback_locked(f, i) < 0)
            error = errno;
    mutex_unlock(&s->mutex);
    return error ? vm_error(error) : 0;
}

void vm_file_evict_locked(vm_file_t *f, size_t page) {
    vm_page_t *p = &f->region->pages[page];
    file_unmap(f, page);
    assert(!p->dirty);
    bool stored = p->stored;
    if(f->space->frames) {
        pool_release(f, page);
        *p = (vm_page_t){0};
    }
    else
        vm_free_pages(p, 1);
    ++f->space->pager.evictions;
    p->stored = stored;
    --f->info.resident_pages;
    f->info.charged_bytes -= VM_PAGE_BYTES;
}

int vm_file_evict(vm_file_t *f, size_t page) {
    if(vm_caller() < 0)
        return -1;
    if(!f || page >= f->info.pages)
        return vm_error(EINVAL);
    vm_space_t *s = f->space;
    if(mutex_lock(&s->mutex) < 0)
        return -1;
    if(f->job || f->syncing || f->window || vm_file_page_busy(f, page)) {
        mutex_unlock(&s->mutex);
        return vm_error(EBUSY);
    }
    if(vm_file_writeback_locked(f, page) < 0) {
        int error = errno;
        mutex_unlock(&s->mutex);
        return vm_error(error);
    }
    if(f->region->pages[page].protection)
        vm_file_evict_locked(f, page);
    mutex_unlock(&s->mutex);
    return 0;
}

int vm_file_cancel(vm_file_t *f) {
    if(vm_caller() < 0)
        return -1;
    if(!f)
        return vm_error(EINVAL);
    if(mutex_lock(&f->space->mutex) < 0)
        return -1;
    {
        irq_disable_scoped();
        f->info.cancelled = 1;
        vm_demand_error(f, ECANCELED);
        demand_complete(f);
    }
    mutex_unlock(&f->space->mutex);
    return 0;
}

int vm_file_close(vm_file_t *f, int *source_close_error) {
    if(vm_caller() < 0)
        return -1;
    if(!f || !source_close_error)
        return vm_error(EINVAL);
    vm_space_t *s = f->space;
    if(mutex_lock(&s->mutex) < 0)
        return -1;
    if(f->job || f->syncing || f->info.loading_pages || f->demand_uses) {
        mutex_unlock(&s->mutex);
        return vm_error(EBUSY);
    }
    vm_region_t *r = f->region;
    for(size_t i = 0; i < f->info.pages; ++i) {
        /* Only a process-private anonymous swap area dies with its owner. */
        if(r->pages[i].pins || (r->pages[i].dirty && !(s->user && f->swap))) {
            mutex_unlock(&s->mutex);
            return vm_error(EBUSY);
        }
    }
    if(s->frames) {
        size_t first = r->base / VM_PAGE_BYTES;
        pool_unpin_tables(s, first, first + f->info.pages);
    }
    vm_unmap(s, r->base, r->bytes);
    if(s->frames) {
        for(size_t i = 0; i < s->pager.frames; ++i)
            if(s->frames[i].file == f)
                s->frames[i].file = NULL;
    }
    else
        vm_free_pages(r->pages, f->info.pages);
    vm_region_t **link = &s->regions;
    while(*link != r)
        link = &(*link)->next;
    *link = r->next;
    free(r);
    mutex_unlock(&s->mutex);
    int error = !f->device && fs_close(f->fd) < 0 ? errno : 0;
    free(f->staging);
    free(f);
    *source_close_error = error;
    return 0;
}

/* Executable regions share this registry, never the ordinary-data API. A
   region operation claim spans unlocked allocation/copy/free. Short IRQ fences
   publish status on this single CPU; the space mutex serializes page tables
   with ordinary data owners. Query may inspect a claimed operation. */
struct vm_exec_region {
    vm_space_t *space;
    vm_region_t *region;
    mmucontext_t *context;
    unsigned asid;
    vm_exec_load_t *load;
    vm_exec_info_t info;
    bool busy;
};

struct vm_exec_load {
    vm_exec_region_t *owner;
    mmusubcontext_t *spare[2];
    unsigned first_top, table_count;
    bool begun;
    uint8_t plan[];
};

#define EXEC_PHASE(p) (1u << (p))

static int exec_claim(vm_exec_region_t *e, unsigned phases) {
    if(vm_caller() < 0)
        return -1;
    if(!e)
        return vm_error(EINVAL);
    irq_disable_scoped();
    if(e->busy || !(phases & EXEC_PHASE(e->info.phase)))
        return vm_error(EBUSY);
    e->busy = true;
    return 0;
}

static void exec_finish(vm_exec_region_t *e, vm_exec_phase_t phase) {
    irq_disable_scoped();
    e->info.phase = phase;
    e->busy = false;
}

static int exec_context(vm_exec_region_t *e) {
    if(e->space->context != e->context)
        return vm_error(EBUSY);
    return mmu_vm_context_matches(e->context, e->asid);
}

static void exec_charge(vm_exec_region_t *e, size_t bytes, bool add,
                         bool backing) {
    irq_disable_scoped();
    size_t *charge = backing ? &e->info.backing_bytes : &e->info.metadata_bytes;
    if(add) *charge += bytes;
    else *charge -= bytes;
}

int vm_exec_reserve(vm_space_t *s, void *base, size_t bytes,
                    vm_exec_region_t **out) {
    if(vm_caller() < 0)
        return -1;
    if(!s || !base || !out || bytes > 1024u * 1024u ||
       !vm_range(s, (uintptr_t)base, bytes))
        return vm_error(EINVAL);
    size_t count = bytes / VM_PAGE_BYTES;
    size_t region_bytes = sizeof(vm_region_t) + count * sizeof(vm_page_t);
    vm_exec_region_t *e = calloc(1, sizeof(*e));
    vm_region_t *r = calloc(1, region_bytes);
    if(!e || !r) {
        free(r);
        free(e);
        return vm_error(ENOMEM);
    }
    r->base = (uintptr_t)base;
    r->bytes = bytes;
    r->exec = e;
    e->space = s;
    e->region = r;
    e->context = s->context;
    e->asid = s->context->asid;
    size_t table_span = VM_PAGE_BYTES * MMU_SUB_PAGES;
    size_t tables = (r->base + bytes - 1) / table_span - r->base / table_span + 1;
    e->info = (vm_exec_info_t){.base = base, .bytes = bytes,
        .phase = VM_EXEC_EMPTY, .metadata_bytes = sizeof(*e) + region_bytes,
        .table_budget_bytes = tables * sizeof(mmusubcontext_t)};
    if(mutex_lock(&s->mutex) < 0) {
        int error = errno;
        free(r); free(e);
        return vm_error(error);
    }
    vm_region_t **link = &s->regions;
    while(*link && (*link)->base + (*link)->bytes <= r->base)
        link = &(*link)->next;
    if(*link && (*link)->base < r->base + bytes) {
        mutex_unlock(&s->mutex);
        free(r); free(e);
        return vm_error(EEXIST);
    }
    r->next = *link;
    *link = r;
    *out = e;
    mutex_unlock(&s->mutex);
    return 0;
}

int vm_exec_query(vm_exec_region_t *e, vm_exec_info_t *out) {
    if(vm_caller() < 0)
        return -1;
    if(!e || !out)
        return vm_error(EINVAL);
    if(mutex_lock(&e->space->mutex) < 0)
        return -1;
    {
        irq_disable_scoped();
        *out = e->info;
    }
    mutex_unlock(&e->space->mutex);
    return 0;
}

int vm_exec_check_context(vm_exec_region_t *e) {
    if(vm_caller() < 0)
        return -1;
    if(!e)
        return vm_error(EINVAL);
    return exec_context(e);
}

static void exec_free_load(vm_exec_load_t *l) {
    vm_exec_region_t *e = l->owner;
    for(unsigned i = 0; i < l->table_count; ++i)
        free(l->spare[i]);
    size_t bytes = sizeof(*l) + e->region->bytes / VM_PAGE_BYTES;
    free(l);
    exec_charge(e, bytes, false, false);
}

int vm_exec_prepare(vm_exec_region_t *e, const uint8_t *plan,
                    size_t count, vm_exec_load_t **out) {
    if(exec_claim(e, EXEC_PHASE(VM_EXEC_EMPTY) | EXEC_PHASE(VM_EXEC_READY)) < 0)
        return -1;
    vm_exec_phase_t before = e->info.phase;
    int error = EINVAL;
    vm_exec_load_t *l = NULL;
    if(!plan || !out || count != e->region->bytes / VM_PAGE_BYTES)
        goto fail;
    if(exec_context(e) < 0) { error = errno; goto fail; }
    l = calloc(1, sizeof(*l) + count);
    if(!l) { error = ENOMEM; goto fail; }
    l->owner = e;
    exec_charge(e, sizeof(*l) + count, true, false);
    memcpy(l->plan, plan, count);
    bool executable = false;
    for(size_t i = 0; i < count; ++i) {
        unsigned p = l->plan[i];
        if(p != VM_EXEC_PAGE_ABSENT && p != VM_EXEC_PAGE_READ &&
           p != VM_EXEC_PAGE_RX && p != VM_EXEC_PAGE_RW)
            goto fail;
        executable |= p == VM_EXEC_PAGE_RX;
    }
    if(!executable)
        goto fail;
    unsigned span = VM_PAGE_BYTES * MMU_SUB_PAGES;
    l->first_top = e->region->base / span;
    l->table_count = (e->region->base + e->region->bytes - 1) / span - l->first_top + 1;
    /* Allocate fallback capacity even when a shared table currently exists:
       another data operation may reclaim that table before publication. */
    for(unsigned i = 0; i < l->table_count; ++i) {
        l->spare[i] = calloc(1, sizeof(*l->spare[i]));
        if(!l->spare[i]) { error = ENOMEM; goto fail; }
    }
    {
        irq_disable_scoped();
        e->load = l;
        *out = l;
    }
    exec_finish(e, VM_EXEC_PREPARED);
    return 0;
fail:
    if(l) exec_free_load(l);
    exec_finish(e, before);
    return vm_error(error);
}

static int exec_load_claim(vm_exec_load_t *l, unsigned phases) {
    if(vm_caller() < 0)
        return -1;
    if(!l)
        return vm_error(EINVAL);
    if(exec_claim(l->owner, phases) < 0)
        return -1;
    if(l->owner->load != l) {
        exec_finish(l->owner, l->owner->info.phase);
        return vm_error(EINVAL);
    }
    return 0;
}

/* Called with an operation claim, never with a manager lock. On a checked
   failure retain every backing allocation, including already-unmapped pages.
   Retrying is safe; only after every page retires is anything freed. */
static int exec_cleanup(vm_exec_region_t *e) {
    vm_space_t *s = e->space;
    vm_region_t *r = e->region;
    mmusubcontext_t *dead[2] = {0};
    if(s->context != e->context || e->context->asid != (int)e->asid)
        return vm_error(EIO);
    if(mutex_lock(&s->mutex) < 0)
        return -1;
    for(size_t i = 0; i < r->bytes / VM_PAGE_BYTES; ++i) {
        vm_page_t *p = &r->pages[i];
        int physical = p->backing
            ? (int)(((uintptr_t)p->backing & MEM_AREA_CACHE_MASK) / VM_PAGE_BYTES) : -1;
        if(mmu_exec_unmap(e->context, r->base / VM_PAGE_BYTES + i,
                          physical, p->protection != 0) < 0) {
            int error = errno;
            mutex_unlock(&s->mutex);
            return vm_error(error);
        }
        p->protection = 0;
    }
    unsigned span = VM_PAGE_BYTES * MMU_SUB_PAGES;
    unsigned first = r->base / span;
    unsigned count = (r->base + r->bytes - 1) / span - first + 1;
    for(unsigned i = 0; i < count; ++i)
        dead[i] = mmu_exec_detach_empty(e->context, first + i);
    mutex_unlock(&s->mutex);
    for(size_t i = 0; i < r->bytes / VM_PAGE_BYTES; ++i) {
        vm_page_t *p = &r->pages[i];
        if(p->backing) {
            free(p->backing);
            p->backing = NULL;
            exec_charge(e, VM_PAGE_BYTES, false, true);
        }
    }
    for(unsigned i = 0; i < count; ++i)
        free(dead[i]);
    return 0;
}

int vm_exec_begin(vm_exec_load_t *l) {
    if(exec_load_claim(l, EXEC_PHASE(VM_EXEC_PREPARED)) < 0)
        return -1;
    vm_exec_region_t *e = l->owner;
    {
        irq_disable_scoped();
        l->begun = true;
        e->info.phase = VM_EXEC_FAILED;
        e->info.published = 0;
    }
    if(exec_context(e) < 0) {
        int error = errno;
        exec_finish(e, VM_EXEC_FAILED);
        return vm_error(error);
    }
    if(exec_cleanup(e) < 0) {
        int error = errno;
        exec_finish(e, VM_EXEC_CLEANUP);
        return vm_error(error);
    }
    for(size_t i = 0; i < e->region->bytes / VM_PAGE_BYTES; ++i) {
        if(l->plan[i] == VM_EXEC_PAGE_ABSENT)
            continue;
        void *p = aligned_alloc(VM_PAGE_BYTES, VM_PAGE_BYTES);
        if(!p) {
            exec_finish(e, VM_EXEC_FAILED);
            return vm_error(ENOMEM);
        }
        e->region->pages[i].backing = p;
        exec_charge(e, VM_PAGE_BYTES, true, true);
        memset(p, 0, VM_PAGE_BYTES);
    }
    exec_finish(e, VM_EXEC_WRITING);
    return 0;
}

static int exec_copy(vm_exec_load_t *l, size_t offset, const void *source,
                      size_t bytes, bool zero) {
    if(exec_load_claim(l, EXEC_PHASE(VM_EXEC_WRITING)) < 0)
        return -1;
    vm_exec_region_t *e = l->owner;
    vm_region_t *r = e->region;
    if(offset > r->bytes || bytes > r->bytes - offset || (!zero && bytes && !source))
        goto bad_range;
    if(bytes) {
        size_t first = offset / VM_PAGE_BYTES;
        size_t last = (offset + bytes - 1) / VM_PAGE_BYTES;
        for(size_t i = first; i <= last; ++i) {
            if(!l->plan[i] || !r->pages[i].backing)
                goto bad_range;
        }
    }
    const uint8_t *src = source;
    while(bytes) {
        size_t page = offset / VM_PAGE_BYTES, pos = offset % VM_PAGE_BYTES;
        size_t n = VM_PAGE_BYTES - pos;
        if(n > bytes) n = bytes;
        uint8_t *dst = (uint8_t *)r->pages[page].backing + pos;
        if(zero) memset(dst, 0, n);
        else { memcpy(dst, src, n); src += n; }
        bytes -= n;
        offset += n;
    }
    exec_finish(e, VM_EXEC_WRITING);
    return 0;
bad_range:
    exec_finish(e, VM_EXEC_FAILED);
    return vm_error(EINVAL);
}

int vm_exec_write(vm_exec_load_t *l, size_t offset, const void *src, size_t bytes) {
    return exec_copy(l, offset, src, bytes, false);
}
int vm_exec_zero(vm_exec_load_t *l, size_t offset, size_t bytes) {
    return exec_copy(l, offset, NULL, bytes, true);
}

int vm_exec_publish(vm_exec_load_t **load) {
    if(vm_caller() < 0)
        return -1;
    if(!load || !*load)
        return vm_error(EINVAL);
    vm_exec_load_t *l = *load;
    if(exec_load_claim(l, EXEC_PHASE(VM_EXEC_WRITING)) < 0)
        return -1;
    vm_exec_region_t *e = l->owner;
    int error;
    if(exec_context(e) < 0) { error = errno; goto fail; }
    if(mutex_lock(&e->space->mutex) < 0) { error = errno; goto fail; }
    for(size_t i = 0; i < e->region->bytes / VM_PAGE_BYTES; ++i) {
        if(!l->plan[i]) continue;
        vm_page_t *p = &e->region->pages[i];
        unsigned vpn = e->region->base / VM_PAGE_BYTES + i;
        if(!p->backing) { error = EIO; goto fail_locked; }
        if(mmu_exec_map(e->context, vpn,
                ((uintptr_t)p->backing & MEM_AREA_CACHE_MASK) / VM_PAGE_BYTES,
                l->plan[i] == VM_EXEC_PAGE_RW ? MMU_KERNEL_RDWR : MMU_KERNEL_RDONLY,
                &l->spare[vpn / MMU_SUB_PAGES - l->first_top]) < 0) {
            error = errno;
            goto fail_locked;
        }
        p->protection = l->plan[i];
    }
    mutex_unlock(&e->space->mutex);
    exec_free_load(l);
    {
        irq_disable_scoped();
        e->load = NULL;
        e->info.published = 1;
        *load = NULL;
    }
    exec_finish(e, VM_EXEC_READY);
    return 0;
fail_locked:
    mutex_unlock(&e->space->mutex);
fail:
    exec_finish(e, VM_EXEC_FAILED);
    return vm_error(error);
}

int vm_exec_abort(vm_exec_load_t **load) {
    if(vm_caller() < 0)
        return -1;
    if(!load || !*load)
        return vm_error(EINVAL);
    vm_exec_load_t *l = *load;
    if(exec_load_claim(l, EXEC_PHASE(VM_EXEC_PREPARED) | EXEC_PHASE(VM_EXEC_WRITING) |
                          EXEC_PHASE(VM_EXEC_FAILED) | EXEC_PHASE(VM_EXEC_CLEANUP)) < 0)
        return -1;
    vm_exec_region_t *e = l->owner;
    bool begun = l->begun;
    if(begun && exec_cleanup(e) < 0) {
        int error = errno;
        exec_finish(e, VM_EXEC_CLEANUP);
        return vm_error(error);
    }
    exec_free_load(l);
    {
        irq_disable_scoped();
        e->load = NULL;
        *load = NULL;
        if(begun) e->info.published = 0;
    }
    exec_finish(e, e->info.published ? VM_EXEC_READY : VM_EXEC_EMPTY);
    return 0;
}

int vm_exec_retire(vm_exec_region_t *e) {
    if(exec_claim(e, EXEC_PHASE(VM_EXEC_READY) | EXEC_PHASE(VM_EXEC_EMPTY) |
                     EXEC_PHASE(VM_EXEC_CLEANUP)) < 0)
        return -1;
    if(e->load) {
        exec_finish(e, e->info.phase);
        return vm_error(EBUSY);
    }
    if(e->info.phase == VM_EXEC_EMPTY) {
        exec_finish(e, VM_EXEC_EMPTY);
        return 0;
    }
    {
        irq_disable_scoped();
        e->info.published = 0;
        e->info.phase = VM_EXEC_CLEANUP;
    }
    if(exec_cleanup(e) < 0) {
        int error = errno;
        exec_finish(e, VM_EXEC_CLEANUP);
        return vm_error(error);
    }
    exec_finish(e, VM_EXEC_EMPTY);
    return 0;
}

int vm_exec_destroy(vm_exec_region_t **region) {
    if(vm_caller() < 0)
        return -1;
    if(!region || !*region)
        return vm_error(EINVAL);
    vm_exec_region_t *e = *region;
    if(exec_claim(e, EXEC_PHASE(VM_EXEC_EMPTY)) < 0)
        return -1;
    if(e->load || e->info.backing_bytes) {
        exec_finish(e, VM_EXEC_EMPTY);
        return vm_error(EBUSY);
    }
    if(mutex_lock(&e->space->mutex) < 0) {
        int error = errno;
        exec_finish(e, VM_EXEC_EMPTY);
        return vm_error(error);
    }
    vm_region_t **link = &e->space->regions;
    while(*link && *link != e->region)
        link = &(*link)->next;
    if(!*link) {
        mutex_unlock(&e->space->mutex);
        exec_finish(e, VM_EXEC_CLEANUP);
        return vm_error(EIO);
    }
    *link = e->region->next;
    mutex_unlock(&e->space->mutex);
    free(e->region);
    free(e);
    *region = NULL;
    return 0;
}

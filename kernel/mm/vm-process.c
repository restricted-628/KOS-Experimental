/* KallistiOS ##version##
   Private user address spaces on ordinary kernel threads. */
#include "vm-process-private.h"
#include "vm-file-internal.h"
#include "vm-demand-private.h"
#include "vm-image.h"
#include <kos/cache.h>
#include <dc/memory.h>
#include <arch/arch.h>
#include <stdlib.h>
#include <string.h>

typedef struct process {
    struct process *next;
    kthread_t *carrier;
    mmucontext_t *context;
    vm_space_t *space;
    vm_file_t *file;
    vm_file_demand_t *use;
    irq_context_t kernel, suspended;
    uintptr_t demand_base;
    vm_pin_t *pin;
    vm_region_t *view;
    const vm_page_t *source;
    void **spares;
    size_t available;
    uint32_t fault_address;
    irq_t fault_event;
    vm_process_result_t result;
    vm_process_info_t info;
    uint32_t entry, argument, stack_base;
    enum { PREPARING, ENTERING, USER, PAGING, RESUMING, FINISHED } state;
} process_t;

/* Accessed with interrupts blocked, including on the scheduling path. */
static process_t *processes, *running;
static mmucontext_t *previous;
static uint32_t previous_asid, sequence;
extern uint32_t vm_process_kernel_gbr;

static process_t *owner(const kthread_t *thread) {
    for(process_t *p = processes; p; p = p->next)
        if(p->carrier == thread)
            return p;
    return NULL;
}

bool vm_process_owns(const kthread_t *thread) {
    return owner(thread) != NULL;
}

int vm_process_snapshot(int tid, vm_process_info_t *out) {
    if(!out)
        return vm_error(EINVAL);
    irq_disable_scoped();
    for(process_t *p = processes; p; p = p->next) {
        if((p->state == USER || p->state == PAGING) && p->carrier->tid == tid) {
            *out = p->info;
            return 1;
        }
    }
    return 0;
}

/* IRQ return and thd_pass both end here, with the final thread selected. */
void vm_process_resume(void) {
    if(running || !processes)
        return;
    process_t *p = owner(thd_current);
    if(!p || p->state != USER)
        return;
    vm_process_kernel_gbr = p->kernel.gbr;
    previous = mmu_cxt_current;
    previous_asid = mmu_process_select(p->context, p->info.asid);
    running = p;
}

static void finish(process_t *p, irq_context_t *frame, uint32_t event, uint32_t address) {
    p->result.exception = event;
    p->result.pc = frame->pc;
    p->result.address = address;
    p->state = FINISHED;
    *frame = p->kernel;
}

bool vm_process_exception(int code, irq_t event, irq_context_t *frame, unsigned trap) {
    if(frame->sr & 0x40000000u) {
        if(code == 3 || event != EXC_TRAPA || trap != 0x77)
            return false;
        process_t *p = owner(thd_current);
        if(!p || (p->state != ENTERING && p->state != RESUMING))
            return false;
        p->kernel = *frame;
        if(p->state == RESUMING) {
            *frame = p->suspended;
            p->state = USER;
            return true;
        }
        memset(frame, 0, sizeof(*frame));
        frame->pc = p->entry;
        frame->r[4] = p->argument;
        frame->r[5] = VM_PROCESS_DATA;
        frame->r[15] = VM_PROCESS_TOP;
        frame->fpscr = 0x40000;
        p->state = USER;
        return true;
    }

    process_t *p = running;
    if(!p || p->carrier != thd_current)
        return false;
    uint32_t sp = frame->r[15];
    bool valid_stack = sp >= p->stack_base && sp <= VM_PROCESS_TOP;
    uint32_t address = *(volatile uint32_t *)SH4_REG_MMU_TEA;
    if(valid_stack && code != 3 &&
       (event == EXC_DTLB_MISS_READ || event == EXC_DTLB_MISS_WRITE) &&
       mmu_process_refill(p->context, address, event == EXC_DTLB_MISS_WRITE))
        return true;

    /* Device handlers and scheduling must see the kernel's address space. */
    mmu_process_select(previous, previous_asid);
    running = NULL;
    if(!valid_stack) {
        finish(p, frame, EXC_DATA_ADDRESS_WRITE, sp);
        return code != 3;
    }
    if(code == 3)
        return false;
    bool store = event == EXC_DTLB_MISS_WRITE || event == EXC_DTLB_PV_WRITE;
    bool copy = store && p->spares && address >= VM_PROCESS_SHARED &&
                address - VM_PROCESS_SHARED < p->view->bytes;
    if(copy || (p->use && address >= p->demand_base &&
       (address - p->demand_base) / VM_PAGE_BYTES < p->info.demand_pages &&
       (event == EXC_DTLB_MISS_READ || (p->file->swap && store)))) {
        p->suspended = *frame;
        p->fault_address = address;
        p->fault_event = event;
        p->state = PAGING;
        *frame = p->kernel;
        return true;
    }
    if(event == EXC_TRAPA && trap == 0x78) {
        switch(frame->r[0]) {
            case VM_SYS_EXIT:
                p->result.status = frame->r[4];
                finish(p, frame, 0, 0);
                return true;
            case VM_SYS_GETPID:
                frame->r[0] = p->info.pid;
                return true;
            case VM_SYS_YIELD:
                frame->r[0] = 0;
                thd_schedule(false);
                return true;
            case VM_SYS_PUTC:
                if(p->result.length < sizeof(p->result.output) - 1) {
                    p->result.output[p->result.length++] = (char)frame->r[4];
                    frame->r[0] = 0;
                }
                else
                    frame->r[0] = (uint32_t)-ENOSPC;
                return true;
        }
    }
    /* Do not send unknown traps to privileged KOS handlers. TEA is only
       meaningful for memory exceptions. */
    finish(p, frame, event, event >= 0x40 && event <= 0x100 ? address : 0);
    return true;
}

static size_t rounded(size_t bytes) {
    return (bytes + VM_PAGE_BYTES - 1) & ~(VM_PAGE_BYTES - 1);
}

/* Use the same reservations, backing allocator and cache retirement as data.
   Only private, unpublished process regions may acquire user permissions. */
static int segment(process_t *p, uintptr_t base, size_t bytes,
                   const void *src, size_t length, bool code, file_t *fd) {
    void *address;
    if(!bytes)
        return 0;
    if(vm_reserve(p->space, (void *)base, bytes, &address) < 0 ||
       vm_commit(p->space, address, bytes, code ? VM_READ : VM_READWRITE) < 0)
        return -1;
    vm_region_t *region = p->space->regions;
    while(region->base != base)
        region = region->next;
    for(size_t i = 0; i < bytes; i += VM_PAGE_BYTES) {
        void *backing = region->pages[i / VM_PAGE_BYTES].backing;
        if(i < length) {
            size_t n = length - i;
            if(n > VM_PAGE_BYTES)
                n = VM_PAGE_BYTES;
            if(fd) {
                ssize_t got = fs_read(*fd, backing, n);
                if(got < 0 || (size_t)got != n)
                    return vm_error(got < 0 ? errno : EIO);
            }
            else
                memcpy(backing, (const uint8_t *)src + i, n);
            dcache_purge_range((uintptr_t)backing, VM_PAGE_BYTES);
        }
        icache_inval_range(base + i, VM_PAGE_BYTES);
    }
    p->info.pages += bytes / VM_PAGE_BYTES;
    return 0;
}

/* A private reservation owns only the copies. Its other translations
   borrow backing under a single file pin. Never set the SH-4 shared bit. */
static int map_view(process_t *p, size_t index, void *page, page_prot_t key) {
    uintptr_t address = VM_PROCESS_SHARED + index * VM_PAGE_BYTES;
    if(mmu_page_map_ex(p->context, address / VM_PAGE_BYTES,
                       ((uintptr_t)page & MEM_AREA_CACHE_MASK) / VM_PAGE_BYTES,
                       1, key, MMU_CACHE_BACK, false, true) < 0)
        return -1;
    icache_inval_range(address, VM_PAGE_BYTES);
    return 0;
}

static int share(process_t *p, const vm_process_shared_t *v) {
    vm_file_t *f = v->file;
    size_t bytes = v->count * VM_PAGE_BYTES;
    void *address;
    if(vm_pin_acquire(f->space, (void *)(f->region->base + v->first * VM_PAGE_BYTES),
                      bytes, VM_PIN_READ, &p->pin) < 0 ||
       vm_reserve(p->space, (void *)VM_PROCESS_SHARED, bytes, &address) < 0)
        return -1;
    p->source = f->region->pages + v->first;
    p->view = p->space->regions;
    while(p->view->base != VM_PROCESS_SHARED)
        p->view = p->view->next;
    if(v->private_pages) {
        p->spares = calloc(v->private_pages, sizeof(void *));
        if(!p->spares)
            return vm_error(ENOMEM);
        while(p->available < v->private_pages) {
            void *page = aligned_alloc(VM_PAGE_BYTES, VM_PAGE_BYTES);
            if(!page)
                return vm_error(ENOMEM);
            p->spares[p->available++] = page;
        }
    }
    for(size_t i = 0; i < v->count; ++i)
        if(map_view(p, i, p->source[i].backing, MMU_ALL_RDONLY) < 0)
            return -1;
    p->info.pages += v->count;
    return 0;
}

static int recover(process_t *p) {
    uintptr_t address = p->fault_address;
    if(!p->view || address < VM_PROCESS_SHARED) {
        size_t page = (address - p->demand_base) / VM_PAGE_BYTES;
        return vm_demand_user_page(p->use, page, p->fault_event);
    }
    size_t index = (address - VM_PROCESS_SHARED) / VM_PAGE_BYTES;
    vm_page_t *owned = &p->view->pages[index];
    if(owned->backing)
        return vm_error(EACCES);
    if(!p->available)
        return vm_error(ENOSPC);
    void *copy = p->spares[p->available - 1];
    memcpy(copy, p->source[index].backing, VM_PAGE_BYTES);
    dcache_purge_range((uintptr_t)copy, VM_PAGE_BYTES);
    if(map_view(p, index, copy, MMU_ALL_RDWR) < 0)
        return -1;
    --p->available;
    owned->backing = copy;
    owned->protection = VM_READWRITE;
    return 0;
}

static void retire(process_t *p, vm_process_result_t *result) {
    if(p->use && vm_file_demand_end(p->use) < 0)
        arch_panic("process paging still active");
    if(p->file) {
        int error;
        if(vm_file_close(p->file, &error) < 0)
            arch_panic("process file still owned");
        if(error && !p->result.paging_error)
            p->result.paging_error = error;
    }
    if(p->space) {
        while(p->space->regions) {
            vm_region_t *r = p->space->regions;
            icache_inval_range(r->base, r->bytes);
            if(vm_release(p->space, (void *)r->base) < 0)
                arch_panic("process region still owned");
        }
        if(vm_space_destroy(p->space) < 0)
            arch_panic("process space still owned");
    }
    if(p->pin && vm_pin_release(p->pin) < 0)
        arch_panic("process view still pinned");
    while(p->available)
        free(p->spares[--p->available]);
    free(p->spares);
    mmu_context_destroy(p->context);
    {
        irq_disable_scoped();
        process_t **link = &processes;
        while(*link != p)
            link = &(*link)->next;
        *link = p->next;
    }
    if(result)
        *result = p->result;
    free(p);
}

/* Claim before any loader I/O, including reads of untrusted headers. */
int vm_process_claim(process_t **out) {
    if(vm_caller() < 0)
        return -1;
    if(!thd_current || (thd_current->flags & THD_SERVICE_EXECUTOR) ||
       _thd_continuation_stack_bounds(thd_current, (uintptr_t)&out, NULL, NULL))
        return vm_error(ENOTSUP);
    {
        irq_disable_scoped();
        if(owner(thd_current))
            return vm_error(EBUSY);
    }
    process_t *p = aligned_alloc(32, sizeof(*p));
    if(!p)
        return vm_error(ENOMEM);
    memset(p, 0, sizeof(*p));
    p->carrier = thd_current;
    {
        irq_disable_scoped();
        p->next = processes;
        processes = p;
    }
    *out = p;
    return 0;
}

int vm_process_complete(process_t *p, int rc, vm_process_result_t *result) {
    int error = errno;
    retire(p, rc < 0 ? NULL : result);
    if(rc < 0)
        errno = error;
    return rc;
}

int vm_process_run(const vm_process_image_t *image, vm_process_result_t *result) {
    return vm_process_run_shared(image, NULL, result);
}

int vm_process_run_shared(const vm_process_image_t *image,
                          const vm_process_shared_t *view, vm_process_result_t *result) {
    process_t *p;
    if(!image || !result)
        return vm_error(EINVAL);
    if(vm_process_claim(&p) < 0)
        return -1;
    int rc = vm_process_launch(p, image, view, NULL);
    return vm_process_complete(p, rc, result);
}

int vm_process_launch(process_t *p, const vm_process_image_t *image,
                      const vm_process_shared_t *view, file_t *fd) {
    size_t limit = VM_PROCESS_DATA - VM_PROCESS_CODE;
    if(!image->name || (!fd && !image->code) || !image->code_bytes ||
       image->code_bytes > limit || image->entry_offset >= image->code_bytes ||
       ((image->code_bytes | image->entry_offset) & 1) ||
       (!fd && image->data_bytes && !image->data) || image->data_bytes > limit ||
       image->bss_bytes > limit - image->data_bytes ||
       !image->stack_bytes || image->stack_bytes > limit)
        return vm_error(EINVAL);
    const vm_process_paging_t *paging = image->paging;
    size_t span = VM_PROCESS_TOP - VM_PROCESS_CODE;
    if(paging && !fd) {
        if(!!paging->path == !!paging->swap || paging->options.requested ||
           !paging->options.bytes || paging->options.bytes > VM_ARENA_END - VM_PROCESS_PAGED)
            return vm_error(EINVAL);
        span = VM_PROCESS_PAGED - VM_PROCESS_CODE + rounded(paging->options.bytes);
    }
    if(view) {
        vm_file_t *f = view->file;
        if(!f || f->device || !view->count || view->first >= f->info.pages ||
           view->count > f->info.pages - view->first || view->private_pages > view->count ||
           view->count > (VM_ARENA_END - VM_PROCESS_SHARED) / VM_PAGE_BYTES ||
           span > VM_PROCESS_SHARED - VM_PROCESS_CODE)
            return vm_error(EINVAL);
        span = VM_PROCESS_SHARED - VM_PROCESS_CODE + view->count * VM_PAGE_BYTES;
    }
    size_t data = rounded(image->data_bytes + image->bss_bytes);
    size_t stack = rounded(image->stack_bytes);
    if(data + VM_PAGE_BYTES + stack > limit)
        return vm_error(EINVAL);
    p->entry = VM_PROCESS_CODE + image->entry_offset;
    p->argument = image->argument;
    p->stack_base = VM_PROCESS_TOP - stack;
    strncpy(p->info.name, image->name, sizeof(p->info.name) - 1);
    p->context = mmu_process_create();
    if(!p->context)
        return -1;
    p->info.asid = p->context->asid;
    p->space = vm_space_create(p->context, (void *)VM_PROCESS_CODE, span);
    if(!p->space)
        return -1;
    p->space->user = true;
    if((!fd && segment(p, VM_PROCESS_CODE, rounded(image->code_bytes),
                       image->code, image->code_bytes, true, NULL) < 0) ||
       segment(p, VM_PROCESS_DATA, data, image->data, image->data_bytes, false, fd) < 0 ||
       segment(p, p->stack_base, stack, NULL, 0, false, NULL) < 0 ||
       (view && share(p, view) < 0))
        return -1;
    if(paging) {
        vm_file_options_t options = paging->options;
        p->demand_base = fd ? VM_PROCESS_CODE : VM_PROCESS_PAGED;
        options.requested = (void *)p->demand_base;
        if(!options.resident_limit || options.resident_limit > rounded(options.bytes) / VM_PAGE_BYTES)
            return vm_error(EINVAL);
        if(options.resident_limit > options.budget_bytes / VM_PAGE_BYTES)
            return vm_error(EAGAIN);
        if(vm_space_set_page_pool(p->space, options.resident_limit) < 0)
            return -1;
        p->info.frame_limit = options.resident_limit;
        int rc;
        if(fd)
            rc = vm_file_open_image(p->space, fd, &options, &p->file);
        else if(paging->path)
            rc = vm_file_open(p->space, paging->path, &options, &p->file);
        else
            rc = vm_file_open_blockdev(p->space, paging->swap, &options,
                                       VM_BACKING_SWAP, &p->file);
        if(rc < 0)
            return -1;
        p->info.demand_pages = p->file->info.pages;
        if(vm_file_demand_begin(p->file, 0, p->info.demand_pages, &p->use) < 0)
            return -1;
    }
    {
        irq_disable_scoped();
        p->info.pid = p->result.pid = ++sequence;
        p->state = ENTERING;
    }
    for(;;) {
        __asm__ volatile("trapa #0x77" ::: "memory");
        if(p->state != PAGING)
            break;
        if(recover(p) < 0) {
            p->result.paging_error = errno;
            p->result.exception = p->fault_event;
            p->result.address = p->fault_address;
            p->result.pc = p->suspended.pc;
            p->state = FINISHED;
            break;
        }
        /* Snapshot counters only at the carrier boundary. The inspector
           cannot follow a file pointer while teardown is in progress. */
        {
            irq_disable_scoped();
            if(p->file)
                p->info.resident_pages = p->file->info.resident_pages;
            p->info.page_loads = p->space->pager.loads;
            p->info.page_evictions = p->space->pager.evictions;
            p->info.page_writes = p->space->pager.writebacks;
        }
        p->state = RESUMING;
    }
    return p->state == FINISHED ? 0 : vm_error(ENOTSUP);
}

/* KallistiOS ##version##
   File and block-device faults. Pulled from libkallisti by the admission API. */
#include <assert.h>
#include <stdlib.h>
#include "vm-file-internal.h"
#include "vm-internal.h"
#include "vm-demand-private.h"
#ifndef KOS_VM_DP1_HOST_TEST
#include "vm-demand-source-private.h"
#endif

_Static_assert(VM_DP1_USERS <= UINT8_MAX, "page reference count");

struct vm_demand {
    vm_file_t *file;
    kthread_t *carrier;
    mmucontext_t *context;
    uintptr_t low;
    size_t stack_bytes, first, count, page, charge, next;
    unsigned asid, slot;
    uint32_t fpscr, event, address, pteh, mmucr;
    int *errno_location, saved_errno;
    vm_demand_state_t state;
    irq_context_t saved;
    /* Exclusive ranges use a bounded replacement ring. */
    size_t resident[];
};
#define VM_DEMAND_HEADROOM 8192u
static vm_demand_t *demand_slots[VM_DP1_USERS];

static uintptr_t demand_sp(void) {
#ifdef KOS_VM_DP1_HOST_TEST
    return test_demand_sp;
#else
    uintptr_t sp; __asm__ volatile("mov r15,%0" : "=r"(sp)); return sp;
#endif
}
static uint32_t demand_fpscr(void) {
#ifdef KOS_VM_DP1_HOST_TEST
    return 0x40000;
#else
    uint32_t value; __asm__ volatile("sts fpscr,%0" : "=r"(value)); return value;
#endif
}
static bool demand_stack(vm_demand_t *u, uintptr_t raw) {
    if((raw & 3) || raw < u->low || raw-u->low > u->stack_bytes)
        return false;
    uintptr_t aligned = raw & ~(uintptr_t)7;
    return aligned >= u->low && aligned-u->low >= VM_DEMAND_HEADROOM;
}
static int demand_admission_error(vm_file_t *f) {
    irq_disable_scoped();
    if(f->demand_error)
        return f->demand_error;
    return f->info.cancelled ? ECANCELED : 0;
}
static bool demand_page_reclaimable(vm_file_t *f, size_t page) {
    return f->region->pages[page].protection == VM_READ &&
           !vm_file_page_busy(f, page);
}

static bool demand_plan_reclaim(vm_file_t *f, size_t first, size_t count,
                                size_t *reclaim) {
    size_t occupied = count;
    size_t available = 0;
    for(size_t i = 0; i < f->info.pages; ++i) {
        if((i >= first && i < first + count) ||
           !vm_file_page_occupied(f, i))
            continue;
        ++occupied;
        if(demand_page_reclaimable(f, i))
            ++available;
    }
    size_t limit = f->info.resident_limit;
    *reclaim = occupied > limit ? occupied - limit : 0;
    return available >= *reclaim;
}

/* A larger view has one reader. No other user may retain a raw address
   or change the resident set between retirement and fault retry. Seed the
   FIFO from existing pages, including pages outside the requested range. */
static int demand_plan(vm_demand_t *u, size_t *reclaim) {
    vm_file_t *f = u->file;
    if(f->window || f->syncing || f->job)
        return EBUSY;
    if(!f->device && u->count <= f->info.resident_limit)
        return demand_plan_reclaim(f, u->first, u->count, reclaim) ? 0 : EAGAIN;
    if(f->demand_uses || f->info.loading_pages)
        return EBUSY;

    size_t n = 0;
    for(size_t i = 0; i < f->info.pages; ++i) {
        if(f->region->pages[i].pins)
            return EBUSY;
        if(f->region->pages[i].protection)
            u->resident[n++] = i;
    }
    assert(n == f->info.resident_pages);
    u->next = n == f->info.resident_limit ? 0 : n;
    return 0;
}

int vm_file_demand_begin(vm_file_t *f, size_t first, size_t count,
                         vm_file_demand_t **result) {
    if(vm_caller() < 0)
        return -1;
    if(!f || !result || !count || first >= f->info.pages ||
       count > f->info.pages - first)
        return vm_error(EINVAL);
    uintptr_t raw = demand_sp();
    if(!thd_current || _thd_continuation_stack_bounds(thd_current, raw, NULL, NULL))
        return vm_error(ENOTSUP);
    int error = demand_admission_error(f);
    if(error)
        return vm_error(error);
#ifndef KOS_VM_DP1_HOST_TEST
    if(!f->device && fs_iso9660_validate_demand_source(f->fd) < 0)
        return -1;
#endif
    uintptr_t low = (uintptr_t)thd_current->stack;
    size_t bytes = thd_current->stack_size;
    if(!bytes || bytes > UINTPTR_MAX - low || !vm_direct(low) ||
       !vm_direct(low + bytes - 1))
        return vm_error(ENOTSUP);
    if((raw & 3) || raw < low || raw - low > bytes ||
       (raw & ~(uintptr_t)7) < low ||
       (raw & ~(uintptr_t)7) - low < VM_DEMAND_HEADROOM)
        return vm_error(ENOSPC);
    /* User recovery runs on the carrier with its kernel table restored.
       Only IRQ return selects the private user table. */
    if(!f->space->user &&
       mmu_vm_context_matches(f->space->context, f->space->context->asid) < 0)
        return -1;

    size_t limit = f->info.resident_limit;
    size_t slots = (f->device || count > limit) ? limit : 0;
    if(slots > (SIZE_MAX - sizeof(vm_demand_t)) / sizeof(size_t))
        return vm_error(EOVERFLOW);
    size_t charge = sizeof(vm_demand_t) + slots * sizeof(size_t);
    vm_demand_t *u = calloc(1, charge);
    if(!u) {
        error = demand_admission_error(f);
        return vm_error(error ? error : ENOMEM);
    }
    u->file = f;
    u->carrier = thd_current;
    u->context = f->space->context;
    u->low = low;
    u->stack_bytes = bytes;
    u->first = first;
    u->count = count;
    u->charge = charge;
    u->asid = f->space->context->asid;
    u->fpscr = demand_fpscr();
    u->errno_location = &errno;
    u->state = VM_DP1_IDLE;

    if(mutex_lock(&f->space->mutex) < 0) {
        free(u);
        return -1;
    }
    error = demand_admission_error(f);
    size_t reclaim = 0;
    size_t reserve = f->info.fixed_bytes + f->info.table_reserve_bytes +
                     limit * VM_PAGE_BYTES;
    if(!error && (f->demand_bytes > f->info.budget_bytes - reserve ||
       charge > f->info.budget_bytes - reserve - f->demand_bytes))
        error = EAGAIN;
    if(!error)
        error = demand_plan(u, &reclaim);
    if(!error && !vm_pool_can_admit(f))
        error = EAGAIN;
    {
        irq_disable_scoped();
        if(f->demand_error)
            error = f->demand_error;
        unsigned slot = VM_DP1_USERS;
        for(unsigned i = 0; i < VM_DP1_USERS; ++i) {
            if(!error && demand_slots[i] && demand_slots[i]->carrier == thd_current)
                error = EBUSY;
            if(!demand_slots[i] && slot == VM_DP1_USERS)
                slot = i;
        }
        if(!error && slot == VM_DP1_USERS)
            error = EAGAIN;
        if(!error) {
            u->slot = slot;
            demand_slots[slot] = u;
            ++f->demand_uses;
            f->demand_bytes += charge;
            f->info.charged_bytes += charge;
        }
    }
    /* The space mutex excludes pinning and eviction. Keep range scans and
       cache/TLB retirement out of the interrupt-masked critical section. */
    if(!error) {
        vm_pool_admit(f);
        if(slots)
            f->window = u;
        else {
            for(size_t i = first; i < first + count; ++i)
                ++f->region->pages[i].demand_refs;
        }
        for(size_t i = 0; reclaim && i < f->info.pages; ++i) {
            if(demand_page_reclaimable(f, i)) {
                vm_file_evict_locked(f, i);
                --reclaim;
            }
        }
        assert(!reclaim);
    }
    mutex_unlock(&f->space->mutex);
    if(error) {
        free(u);
        return vm_error(error);
    }
    *result = u;
    return 0;
}

int vm_file_demand_end(vm_file_demand_t *u) {
    if(vm_caller() < 0)
        return -1;
    if(!u)
        return vm_error(EINVAL);
    uintptr_t sp = demand_sp();
    if(u->carrier != thd_current || sp < u->low || sp - u->low > u->stack_bytes)
        return vm_error(EPERM);
    vm_file_t *f = u->file;
    if(mutex_lock(&f->space->mutex) < 0)
        return -1;
    bool busy;
    {
        irq_disable_scoped();
        busy = u->state != VM_DP1_IDLE || f->info.loading_pages;
        if(!busy) {
            demand_slots[u->slot] = NULL;
            --f->demand_uses;
            f->demand_bytes -= u->charge;
            f->info.charged_bytes -= u->charge;
        }
    }
    if(!busy) {
        vm_pool_end(f);
        if(f->window)
            f->window = NULL;
        else {
            for(size_t i = u->first; i < u->first + u->count; ++i)
                --f->region->pages[i].demand_refs;
        }
    }
    mutex_unlock(&f->space->mutex);
    if(busy)
        return vm_error(EBUSY);
    free(u);
    return 0;
}

bool vm_demand_defer(mmucontext_t *c, irq_t event, irq_context_t *frame,
                     uint32_t address, uint32_t pteh_value, uint32_t control) {
    /* Caller already excludes IRQs. No locks, allocation or provider lookup. */
    bool write = event == EXC_DTLB_MISS_WRITE || event == EXC_DTLB_PV_WRITE;
    if(!frame || !c || (!write && event!=EXC_DTLB_MISS_READ) || c!=mmu_cxt_current ||
       c->asid<0 || c->asid>255 || (control&0x101u)!=1 ||
       (pteh_value&255)!=(unsigned)c->asid ||
       (frame->sr&0x700000f0u)!=0x40000000u ||
       !vm_direct(frame->pc) || (frame->pc&1) || !vm_direct(frame->r[15])) return false;
    for(unsigned i=0; i<VM_DP1_USERS; ++i) {
        vm_demand_t *u=demand_slots[i];
        if(!u || u->file->space->user || u->carrier!=thd_current || u->context!=c || u->asid!=(unsigned)c->asid ||
           u->state!=VM_DP1_IDLE || !demand_stack(u,frame->r[15])) continue;
        uintptr_t base=u->file->region->base+u->first*VM_PAGE_BYTES;
        if(address<base || address-base>=u->count*VM_PAGE_BYTES) continue;
        size_t page=(address-u->file->region->base)/VM_PAGE_BYTES;
        unsigned prot = u->file->region->pages[page].protection;
        if(write ? (!u->file->device || prot == VM_READWRITE) : prot != 0)
            return false;
        u->saved=*frame; u->saved_errno=*u->errno_location;
        u->event=event; u->address=address; u->pteh=pteh_value; u->mmucr=control;
        u->page=page; u->state=VM_DP1_SAVED;
        frame->pc=(uintptr_t)vm_demand_recover; frame->r[4]=(uintptr_t)u;
        frame->r[15]&=~7u; frame->sr=0x40000000u; frame->fpscr=u->fpscr;
        return true;
    }
    return false;
}

/* One cursor names either the oldest frame or the next empty position.
   A failed load leaves that position empty for a later checked retry. */
static int window_make_room(vm_demand_t *u) {
    vm_file_t *f = u->file;
    if(f->info.resident_pages < f->info.resident_limit)
        return 0;
    size_t victim = u->resident[u->next];
    if(vm_file_writeback_locked(f, victim) < 0)
        return -1;
    vm_file_evict_locked(f, victim);
    return 0;
}

static void window_loaded(vm_demand_t *u, size_t page) {
    u->resident[u->next] = page;
    if(++u->next == u->file->info.resident_limit)
        u->next = 0;
}

int vm_file_demand_prefault(vm_file_demand_t *u, size_t page) {
    if(vm_caller() < 0)
        return -1;
    if(!u || page < u->first || page - u->first >= u->count || u->file->space->user)
        return vm_error(EINVAL);
    if(u->carrier != thd_current || !demand_stack(u, demand_sp()))
        return vm_error(EPERM);
    if(mmu_vm_context_matches(u->context, u->asid) < 0)
        return -1;
    vm_file_t *f = u->file;
    if(mutex_lock(&f->space->mutex) < 0)
        return -1;
    int error = demand_admission_error(f);
    if(!error && (u->state != VM_DP1_IDLE || f->info.loading_pages || f->syncing))
        error = EBUSY;
    if(error || f->region->pages[page].protection) {
        mutex_unlock(&f->space->mutex);
        return error ? vm_error(error) : 0;
    }
    u->state = VM_DP1_LOADING;
    bool window = f->window == u;
    if(window && window_make_room(u) < 0)
        error = errno;
    mutex_unlock(&f->space->mutex);
    if(!error && vm_file_load(f, page, u, NULL, true) < 0)
        error = errno;
    if(window && !error)
        window_loaded(u, page);
    u->state = VM_DP1_IDLE;
    return error ? vm_error(error) : 0;
}

int vm_demand_prepare(vm_demand_t *u) {
    if(vm_caller()<0) return -1;
    if(!u || u->carrier!=thd_current || u->state==VM_DP1_IDLE) return vm_error(EINVAL);
    vm_file_t *f=u->file;
    if(!f->space->user && mmu_vm_context_matches(u->context,u->asid)<0)
        vm_demand_error(f,EBUSY);
    for(;;) {
        if(mutex_lock(&f->space->mutex)<0) return -1;
        uint32_t generation; bool wait=false, ready=false; int error;
        {
            irq_disable_scoped();
            error=f->demand_error;
            generation=f->demand_generation;
            if(f->info.loading_pages) { u->state=VM_DP1_WAITING; wait=true; }
            else if(error) u->state=VM_DP1_FAILED;
            else if(f->region->pages[u->page].protection) { u->state=VM_DP1_RETRY; ready=true; }
            else u->state=VM_DP1_LOADING;
        }
        if(ready && u->event != EXC_DTLB_MISS_READ &&
           vm_file_dirty_locked(f, u->page) < 0) {
            vm_demand_error(f, errno);
            mutex_unlock(&f->space->mutex);
            continue;
        }
        bool window = f->window == u;
        if(!error && !wait && !ready && window && window_make_room(u) < 0) {
            vm_demand_error(f, errno);
            mutex_unlock(&f->space->mutex);
            continue;
        }
        mutex_unlock(&f->space->mutex);
        if(wait) {
            irq_disable_scoped();
            if(f->demand_generation==generation)
                genwait_wait(&f->demand_generation,"vm demand load",0);
            continue;
        }
        if(error) return vm_error(error);
        if(ready) return 0;
        if(vm_file_load(f, u->page, u, NULL, false) < 0) {
            if(errno != EBUSY)
                vm_demand_error(f, errno);
        }
        else if(window)
            window_loaded(u, u->page);
    }
}
/* The process owns the saved frame and the full file range. The same
   prepare loop performs loading, promotion, replacement and writeback. */
int vm_demand_user_page(vm_demand_t *u, size_t page, irq_t event) {
    if(!u || !u->file->space->user || u->carrier != thd_current ||
       u->state != VM_DP1_IDLE || page >= u->count)
        return vm_error(EINVAL);
    u->event = event;
    u->page = page;
    u->state = VM_DP1_SAVED;
    int rc = vm_demand_prepare(u);
    u->state = VM_DP1_IDLE;
    return rc;
}

bool vm_demand_terminal_locked(vm_demand_t *u) {
    return u && u->state==VM_DP1_FAILED && u->file->demand_error &&
           !u->file->info.loading_pages;
}
bool vm_demand_retry_locked(vm_demand_t *u, irq_context_t **saved,
                            irq_context_t **destination) {
    if(!u || u->state!=VM_DP1_RETRY) return false;
    if(u->carrier!=thd_current || mmu_vm_context_matches(u->context,u->asid)<0)
        vm_demand_error(u->file,EBUSY);
    if(u->file->demand_error || u->file->info.loading_pages) return false;
    *u->errno_location=u->saved_errno;
    *saved=&u->saved; *destination=&u->carrier->context;
    u->state=VM_DP1_IDLE;
    return true;
}
void vm_demand_recover(vm_demand_t *u) {
    for(;;) {
        int rc=vm_demand_prepare(u);
        irq_mask_t mask=irq_disable();
        if(rc<0 && vm_demand_terminal_locked(u)) vm_demand_stop();
        irq_context_t *saved,*destination;
        if(!rc && vm_demand_retry_locked(u,&saved,&destination))
            vm_demand_return(saved,destination);
        irq_restore(mask);
    }
}

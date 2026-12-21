/* KallistiOS ##version##
   Private layout shared by the VM manager and its optional fault recovery. */
#ifndef KOS_VM_FILE_INTERNAL_H
#define KOS_VM_FILE_INTERNAL_H
#include <kos/vm.h>
#include <kos/blockdev.h>
#include <kos/vm_exec.h>
#include <kos/fs.h>
#include <kos/mutex.h>
#include <errno.h>

#define VM_PAGE_BYTES 4096u
#define VM_ARENA_END 0x7c000000u

typedef struct vm_page {
    void *backing;
    uint8_t protection;
    uint8_t demand_refs; /* At most one per admitted carrier. */
    bool dirty, stored;
    vm_fault_t *ticket;
    uint32_t pins;
} vm_page_t;

typedef struct vm_region {
    struct vm_region *next;
    uintptr_t base;
    size_t bytes;
    vm_file_t *file;
    vm_exec_region_t *exec;
    vm_page_t pages[];
} vm_region_t;

typedef struct vm_fault_table {
    vm_fault_t *tickets[MMU_SUB_PAGES];
    unsigned count;
} vm_fault_table_t;

typedef struct vm_frame {
    void *data;
    vm_file_t *file;
    size_t page;
    bool recent;
} vm_frame_t;

struct vm_space {
    vm_frame_t *frames;
    size_t hand;
    vm_pager_stats_t pager;
    bool user; /* Only set on private process spaces before first commit. */
    mmucontext_t *context;
    uintptr_t base;
    size_t bytes;
    vm_region_t *regions;
    mutex_t mutex;
    vm_fault_table_t *faults[MMU_PAGES];
    uint64_t generation;
    unsigned ticket_count;
    uint32_t sequence;
    uint32_t pin_count;
};

struct vm_file {
    vm_space_t *space;
    vm_region_t *region;
    file_t fd;
    kos_blockdev_t *device;
    bool swap, syncing;
    vm_file_job_t *job;
    size_t read_first, read_count;
    void *staging;
    vm_file_info_t info;
    size_t loading_page;
    struct vm_demand *window;
    unsigned demand_uses;
    size_t demand_bytes;
    int demand_error;
    uint32_t demand_generation;
};

static inline int vm_error(int error) {
    errno = error;
    return -1;
}

static inline bool vm_direct(uint32_t address) {
    return address >= 0x80000000u && address < 0xa0000000u;
}

/* Transfer the validated open descriptor. On early error the caller
   still owns it if and only if *source != FILEHND_INVALID. */
int vm_file_open_image(vm_space_t *s, file_t *source,
                       const vm_file_options_t *options, vm_file_t **result);
int vm_caller(void);
void vm_demand_error(vm_file_t *file, int error);
int vm_file_load(vm_file_t *file, size_t page, struct vm_demand *reader,
                 vm_file_job_t *job, bool checked);
/* These operations require the owning space mutex. */
bool vm_pool_can_admit(vm_file_t *file);
void vm_pool_admit(vm_file_t *file);
void vm_pool_end(vm_file_t *file);
bool vm_file_page_occupied(vm_file_t *file, size_t page);
bool vm_file_page_busy(vm_file_t *file, size_t page);
int vm_file_writeback_locked(vm_file_t *file, size_t page);
int vm_file_dirty_locked(vm_file_t *file, size_t page);
void vm_file_evict_locked(vm_file_t *file, size_t page);
#endif

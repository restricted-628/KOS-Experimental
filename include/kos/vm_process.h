/* KallistiOS ##version##
   Opt-in SH-4 user programs on a KOS carrier thread. */
#ifndef KOS_VM_PROCESS_H
#define KOS_VM_PROCESS_H
#include <kos/vm.h>
#include <stdint.h>
#include <stddef.h>
__BEGIN_DECLS

#define VM_PROCESS_CODE 0x10000000u
#define VM_PROCESS_DATA 0x10100000u
#define VM_PROCESS_TOP  0x10200000u
#define VM_PROCESS_PAGED 0x10201000u

/** Optional private demand area. Choose exactly one provider. A direct
    ISO path is immutable. A dedicated block device supplies zero-filled
    anonymous swap discarded on exit. Options.requested must be NULL. */
typedef struct {
    const char *path;
    struct kos_blockdev *swap;
    vm_file_options_t options;
} vm_process_paging_t;

#define VM_PROCESS_SHARED 0x11000000u

/** Borrow ready pages of a read-only VM file at VM_PROCESS_SHARED.
    Keep the file open across launch and return. Zero private_pages forbids
    writes. Otherwise reserve this many private copies for first stores. */
typedef struct {
    vm_file_t *file;
    size_t first, count, private_pages;
} vm_process_shared_t;

/** Flat SH-4 image. Code starts at VM_PROCESS_CODE, data at VM_PROCESS_DATA.
    All image pointers are borrowed kernel pointers. The user receives only
    the argument in r4, data address in r5, and initial stack pointer in r15. */
typedef struct {
    const char *name;
    const void *code;
    size_t code_bytes, entry_offset;
    const void *data;
    size_t data_bytes, bss_bytes, stack_bytes;
    uint32_t argument;
    const vm_process_paging_t *paging;
} vm_process_image_t;

/** trapa #0x78, operation in r0, scalar input in r4, result in r0.
    EXIT returns to the kernel caller. PUTC collects bounded output. */
typedef enum {
    VM_SYS_EXIT, VM_SYS_GETPID, VM_SYS_YIELD, VM_SYS_PUTC
} vm_process_call_t;

typedef struct {
    uint32_t pid, status;
    uint32_t exception, pc, address;
    int paging_error;
    size_t length;
    char output[128];
} vm_process_result_t;

typedef struct {
    uint32_t pid, asid, pages, demand_pages;
    char name[32];
    uint32_t resident_pages, frame_limit;
    uint64_t page_loads, page_evictions, page_writes;
} vm_process_info_t;

/** Synchronously run on an ordinary thread with INIT_MMU. Returns -1 on
    launch error. On return 0, inspect result.exception before using status.
    The application must preserve the default MMU and IRQ handlers. */
int vm_process_run(const vm_process_image_t *image, vm_process_result_t *result);
/** Flat launch with a pinned file view. The private demand range, if
    present, must end before the shared view. */
int vm_process_run_shared(const vm_process_image_t *image,
                          const vm_process_shared_t *view, vm_process_result_t *result);

/** Static little-endian SH-4 ET_EXEC on direct ISO. Text uses the file
    pager instead of image.paging. Data, BSS and stack are private. */
typedef struct {
    const char *path;
    size_t stack_bytes, resident_limit, budget_bytes;
    uint32_t argument;
    const vm_process_shared_t *shared;
} vm_process_elf_t;

int vm_process_run_elf(const vm_process_elf_t *program, vm_process_result_t *result);

/** Copy a live process by carrier thread ID. Returns 1 if found, 0 if absent. */
int vm_process_snapshot(int tid, vm_process_info_t *out);
__END_DECLS
#endif

/* KallistiOS ##version##
   Optional compressed RAM backing for anonymous VM swap. */
#ifndef KOS_VM_LZ4_H
#define KOS_VM_LZ4_H
#include <kos/blockdev.h>
#include <stddef.h>
__BEGIN_DECLS

typedef struct vm_lz4 vm_lz4_t;
typedef struct {
    size_t capacity, used_bytes, stored_pages, raw_pages;
    uint64_t reads, writes;
} vm_lz4_stats_t;

/** Allocate logical 4 KiB slots and a payload arena in multiples of 256
    bytes. Metadata and compression workspace are additional. No allocation
    during page I/O. A full arena can reject a write with ENOSPC. */
vm_lz4_t *vm_lz4_create(size_t pages, size_t capacity);

/** Borrow for one VM_BACKING_SWAP mapping or process at a time. Only
    aligned 4 KiB transfers are supported. The VM serializes page I/O. */
kos_blockdev_t *vm_lz4_device(vm_lz4_t *store);

/** Inspect only while idle. Used bytes include internal chunk padding. */
int vm_lz4_query(const vm_lz4_t *store, vm_lz4_stats_t *out);

/** Release only after closing the mapping or returning from the process. */
void vm_lz4_destroy(vm_lz4_t *store);
__END_DECLS
#endif

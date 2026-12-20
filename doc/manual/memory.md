# Memory, caches and store queues

[Manual](../README.md) · [Previous · Interrupts, timers and VBlank](events.md) · [Next · Virtual memory and overlays](virtual.md)

Decide who releases a buffer before choosing an allocator. Use the normal allocator for general objects, a [private heap](../../include/kos/heap.h) for a subsystem with a fixed budget, [VM](virtual.md) for explicit page ownership and the [texture allocator](textures.md) for VRAM. A heap allocation alone gives no device permission to use the address.

## Share a cache line safely

1. Determine the complete byte range touched by the device, including transfer padding. On SH-4 a cache line is 32 bytes. Avoid sharing either boundary line with unrelated mutable data.
2. Check the selected [transfer API](transfer.md). Follow its address and maintenance rules exactly. A P2 pointer does not remove dirty lines that were written through a cached alias.
3. For CPU-produced data, ensure the device sees the latest writes. For device-produced data, prevent old dirty lines from overwriting the result. Keep CPU accesses out of the transfer window until the driver returns ownership.
4. When publishing executable code, synchronize instruction fetch as well as data writes. Use the executable reservation protocol for [mapped code](virtual.md).

[Cache API](../../include/kos/cache.h) · [SH-4 cache](../../kernel/arch/dreamcast/include/dc/cache.h) · [Store queues](../../kernel/arch/dreamcast/include/dc/sq.h) · [Cache example](../../examples/dreamcast/basic/cache-safety) · [Heap example](../../examples/dreamcast/basic/independent-heap)

If a corruption moves when the buffer alignment changes, inspect both boundary lines and any cached alias. If a store-queue upload goes to the wrong address, check that the copy used the pointer returned by the lock operation.

## Detailed reference

- [Caller-backed independent heaps](#caller-backed-independent-heaps)
- [Cache ranges and aliases](#cache-ranges-and-aliases)
- [Whole operand-cache maintenance](#whole-operand-cache-maintenance)
- [Cache-mode transitions](#cache-mode-transitions)
- [Instruction-cache range maintenance with IIX](#instruction-cache-range-maintenance-with-iix)
- [Store-queue ownership and MMU safety](#store-queue-ownership-and-mmu-safety)

## Caller-backed independent heaps

KOS independent heaps provide isolated allocation budgets inside memory owned
by an application or subsystem. They do not replace the process allocator and
have no startup cost, global registry, worker thread, or periodic work.

### Ownership and lifecycle

`mm_heap_create()` aligns the usable bounds of a supplied region inward and
stores all heap and block metadata inside that region. The caller retains
ownership of the region but must not modify or release it while the heap is
live.

Allocation, resizing, release, validation, and statistics are serialized by an
in-place mutex. They may block and are unavailable from interrupt context.
`mm_heap_destroy()` is an externally exclusive lifecycle operation: the owner
must prevent new calls and wait for every existing user before destroying the
heap. Destruction refuses a heap with live allocations.

### Allocation behavior

Every returned pointer is 32-byte aligned. Request sizes and backing-region
address arithmetic are checked for overflow. Free physical neighbors coalesce,
including reallocation shrink remainders, so a completely released heap returns
to one free block.

Invalid, interior, foreign, and already-freed pointers fail with `EINVAL`.
Allocation exhaustion and unrepresentable allocation sizes fail with `ENOMEM`.
A caller can use `mm_heap_get_stats()` to distinguish total free space from the
largest contiguous allocation currently possible.

### Validation and failure policy

Every mutating operation validates physical block placement, bidirectional
links, flags, sizes, totals, and live-allocation accounting before changing the
heap. A successor's entire header and minimum payload must fit within the
arena before any successor fields are read. Detected structural damage fails
with `EFAULT` before allocator mutation.

This is not memory protection or a security boundary. The heap handle must
point to readable, correctly aligned allocator metadata; its arena bounds and
mutex must remain intact. Arbitrary stale handles, damaged arena descriptors,
concurrent backing-memory writes, or inaccessible memory cannot be made safe
by inspecting block links. Callers must own live allocations and not access
them concurrently with free/realloc. Statistics output must not overlap heap
metadata or storage being concurrently modified.

`mm_heap_validate()` exposes the same whole-heap check for diagnostics and
destructive-operation preflight. It does not repair damaged metadata.

### Resource proportionality

The heap object, mutex, block headers, and payloads all occupy only the supplied
region. Code can be removed by section garbage collection when the API is not
referenced. A program that does not create an independent heap reserves no RAM
and performs no work for this facility.

This is a first-fit allocator with whole-heap validation: allocation, free,
resize, validation, statistics and destruction take O(number of blocks) time
in the worst case, while holding a mutex. Reallocation may also copy payload
bytes and calloc must zero its result. It is not a constant-time or IRQ-safe
allocator. Preallocate or use application-owned pools for latency-critical
render/audio loops. This extraction retains the existing validation policy;
it does not silently introduce a fast unchecked alternative.

## Cache ranges and aliases

### Scope

This change hardens the existing instruction- and data-cache APIs. It creates no
threads, allocates no memory, changes no cache mode, and does not enable the MMU.

### Address aliases

The SH-4 cache-control instructions do not operate usefully when their operand
names the direct P2 uncached area. Cache helpers therefore convert a P2 address
to the equivalent P1 cacheable alias before issuing line operations.

P0 and P3 addresses remain unchanged. They can name MMU translations, so
discarding their virtual address bits would operate on the wrong cache tag.

Alias normalization applies to:

- data-cache prefetch and allocation;
- line invalidation, write-back, and purge;
- data-cache range operations;
- instruction-cache range invalidation; and
- instruction/data-cache synchronization.

### Range validation

A cache range is described by a starting byte and a byte count. A zero-length
range is a no-op. A range is also rejected when `start + count - 1` cannot be
represented by `uintptr_t`.

Both endpoints must also fit in one 512 MiB address-area window. This is a
conservative API contract, including within P0: split larger requests at those
boundaries. For example, `0xbfffffe0 + 64 bytes` begins in direct P2 and ends
in translated P3. Normalizing only its first byte would target a different
range. The C helpers and assembly entry points reject it before cache work.
Checks occur once on entry, not as extra validation in the cache-line loop.

Data-cache ranges also normalize their endpoints once, before iteration.
Their loops use internal already-normalized line primitives; standalone line
APIs still accept P2 aliases. Existing volatile assembly and per-line memory
operands are unchanged. This avoids repeating the P2 mask/compare in each
iteration, which SH-4 GCC 16.2 otherwise retained at -O2.

After validation, both the first and final touched cache lines are aligned down
to the 32-byte line boundary. Iteration uses the inclusive final line instead
of an overflowing exclusive endpoint. Large valid data-cache ranges retain the
existing whole-cache thresholds.

These rules preserve the public void interfaces: invalid ranges return without
touching cache state rather than introducing a new error channel.

### Whole-cache purge workspace

The speed-optimized `dcache_purge_all()` implementation uses a 16 KiB aligned
static eviction buffer in each translation unit that emits the inline helper.
Size-optimized builds use an address-array walk instead. A caller that knows
the affected addresses should prefer line or bounded-range maintenance to
avoid pulling that workspace into its binary.

## Whole operand-cache maintenance

Whole-cache writeback uses a P2 non-associative address-array scan. The former
associative address `0xf4000008` could reinterpret physical tag bits as a P0
virtual address with the MMU enabled. An associative write also cannot serve
as an unconditional indexed purge simply by writing zero. The new scan uses
`0xf4000000 + entry * 32` with association disabled.

A valid dirty line is written back by the hardware before its tag is changed.
Writeback retains the physical tag and valid bit while clearing dirty/reserved
bits. Purge writes zero. Invalid entries are left alone. With OCRAM enabled,
entries 128–255 and 384–511 are neither read nor written. OIX does not change
address-array entry selection, so the scan reaches both cache halves.

Whole-cache purge uses the scan in OIX/ORA modes and size-optimized builds.
The normal speed-oriented path retains its existing 16 KiB eviction buffer.
Existing range-to-whole-cache thresholds remain unchanged. Mode selection is
outside the scan; the loop has no page filter or writeback-vs-purge branch.

The helper saves SR, blocks exceptions during the P2 scan, and restores SR
after the required separation. It does not use the stack, allocate memory,
change CCR/PTEH, or add inline-assembly memory clobbers. CCR mode ownership
remains a caller/system responsibility. This does not validate the separate
cache-mode transition routine or make OIX/OCRAM a safe general allocator.

Public reference: the [Renesas SH7750-family hardware manual](https://www.renesas.com/en/document/mah/sh7750-sh7750s-sh7750r-group-users-manual-hardware),
sections 4.3.6 and 4.5.3. The layout here is SH7091/SH7750, not the different
SH7750R RAM-mode layout.

## Cache-mode transitions

`cache_write_ccr(mask, value)` retains the configuration formula
`(old & ~mask) | value`. It now blocks exceptions before reading CCR and runs
the register transaction in P2. This closes the read/modify/write window in
which an interrupt could previously change the configuration after the read.

Retirement follows the **old** ORA setting. With OCRAM disabled, all 512
operand-cache entries are retired. With OCRAM enabled, entries 128-255 and
384-511 belong to scratchpad storage and are excluded from the address-array
scan. Non-associative zero-tag writes retire dirty valid cache lines before
the new mode takes effect. The final CCR write includes OCI to clear all U/V
tags after retirement, including tags formerly associated with scratchpad.
OCI is self-clearing; it is not an extra persistent mode bit.

This follows the SH7750/SH7750S layout in the public
[Renesas hardware manual, sections 4.2, 4.3.6 and 4.5.3](https://www.renesas.com/en/document/mah/sh7750-sh7750s-sh7750r-group-users-manual-hardware).
The SH7750R scratchpad layout is different and is not the Dreamcast target.
The manual describes OCI as a tag operation, not a scratchpad-data clear.
The old helper's writes to scratchpad-associated **tags** were not demonstrated
to corrupt scratchpad **data**; this change does not claim that failure.

### Caller responsibilities

- Quiesce DMA and all cache/scratchpad-workspace users before changing modes.
  CPU exception exclusion is not device synchronization.
- ORA requires OCE. The raw helper does not validate or repair mode choices.
- OCRAM contents remain usable only while ORA stays enabled. Clearing ORA
  relinquishes storage; enabling it again does not restore previous contents.
- OIX changes scratchpad bank addressing. With OIX off, 0x7c001000 and
  0x7c002000 address the two 4 KiB banks; with OIX on, use 0x7c001000 and
  0x7e001000. Do not keep using an unchanged contiguous 8 KiB pointer.
- Supply ICI for instruction-cache transitions as required; the existing
  `icache_toggle_icindex()` does so. This helper adds OCI, not automatic ICI.
- Retirement may write back dirty lines through their existing physical tags.
  This does not make arbitrary SDRAM aliases safe on 32 MiB modifications.

There is no heap, stack, FPU, or new inline-assembly memory clobber in the
transition helper. It does not change startup mode policy or acquire leases.

## Instruction-cache range maintenance with IIX

`arch_icache_inval_range()` and `arch_icache_sync_range()` select the active
instruction-cache indexing scheme once per call, with exceptions blocked.
The normal-mode loop is unchanged. A separate IIX loop substitutes effective
address bit 25 for bit 12 when selecting the cache-address-array entry.

For the Dreamcast's SH-4-compatible 256-entry instruction cache:

| CCR.IIX | Entry-array byte offset |
| --- | --- |
| 0 | `address & 0x1fe0` |
| 1 | `(address & 0x0fe0) \| ((address >> 13) & 0x1000)` |

Instruction fetch indexing and direct cache-array addressing are distinct:
array addresses always select entries with bits 12:5. See sections 4.4.3 and
4.5.1 of the public [SH7750/SH7750S/SH7750R hardware manual](https://www.renesas.com/en/document/mah/sh7750-sh7750s-sh7750r-group-users-manual-hardware).
This implementation uses the SH7750/SH7750S layout, not SH7750R double-size mode.

The IIX loop uses non-associative invalidation from P2, so invalidating an
instruction entry does not depend on finding a translation in the ITLB.
The sync variant issues OCBWB through the original effective data address
(after the existing P2-to-P1 normalization) before invalidating each entry.
It does not substitute an instruction-array address for the data operand.

This does not enable IIX, alter OIX/ORA, change MMU startup, or choose a RAM
workspace policy. Callers still need to use the effective execution address
to invalidate the intended instruction-cache color, and separately synchronize
other aliases where required. Sync needs valid, resident mappings for its
data-cache operations; this is not an inactive-context physical-page API.
Existing range validation, IRQ/SR restoration and P2 return spacing remain.
No heap allocation, FPU use, per-entry mode check or new memory clobber is added.

## Store-queue ownership and MMU safety

The SH-4 store queues are a shared CPU resource. KOS serializes their use with
a recursive mutex and preserves the destination mapping for each nested lock.
The driver provides no thread, fiber, periodic work, or permanent allocation.

### Lock ownership

`sq_lock()` may block and is unavailable from interrupt context. It now returns
`NULL` with `errno` set when the mutex cannot be acquired, the destination is
not 32-byte aligned, the fixed recursion-state capacity is exceeded, or a
recursive caller changed MMU mode during the transaction.

The default recursion-state capacity is eight. All eight entries are usable;
an attempted ninth acquisition fails with `EOVERFLOW` and leaves the outer
eight acquisitions intact.

Only the owning thread may call `sq_unlock()`. A non-owner call is diagnosed
and cannot release or reprogram another thread's transaction.

### MMU coexistence

Each recursion level records whether address translation was enabled when the
mapping was installed. Nested mapping restoration uses that recorded mode.
Changing MMU enablement between `sq_lock()` and its matching `sq_unlock()` is a
programming error because QACR mappings and the two reserved SQ TLB mappings
are not interchangeable.

The driver diagnoses such a transition on unlock. Assertion-enabled builds
stop at the violated invariant. Assertion-disabled builds release the affected
recursion level without guessing which mapping mechanism is safe to program.

The later optional fiber runtime may use this ownership boundary to reject a
cooperative transfer while its carrier thread owns the store queues. Fibers are
not part of this driver and are not required to use any SQ API.

### Checked burst helpers

`sq_cpy()` and the patterned setters validate nonzero operations before
touching hardware:

- destinations must be 32-byte aligned;
- copy sources must be at least 4-byte aligned;
- byte counts must be multiples of 32; and
- source and destination ranges must not wrap the address space.

They return `NULL` with `errno` set on validation or lock failure. A failure
between one-megabyte chunks may leave the already completed prefix visible.
Zero-length operations remain no-ops and return the original destination.

`sq_clr()` retains its legacy void interface. It stops when the underlying
setter fails and leaves the error in `errno`, but cannot return it directly.

### Destination and completion contract

`sq_lock()` returns the SQ pointer for a physical destination or its direct
P1/P2 alias. Check for NULL before writing, and pair only successful locks with
`sq_unlock()`. It is a thread-context blocking operation, not an IRQ API.
The default capacity is eight recursive acquisitions; the ninth fails without
changing the active mapping. A nested unlock restores the outer mapping.
Queue contents are not saved: finish submitting data before nesting. Keep the
MMU enable state fixed throughout a transaction. General translated source or
destination resolution and MMU context retirement are separate work.

Do not substitute `SQ_MASK_DEST()` for the returned pointer in MMU-on code.
Copies/fills reacquire at each 1 MiB batch and at 64 MiB external-area boundaries.
The latter matters because QACR supplies address bits not present in the SQ
pointer when translation is disabled. This does not make nonexistent physical
regions safe to access; the caller must own valid burst-capable destinations.
Renesas documents the address construction and completion-by-store behavior in
[SH7750 hardware manual, section 4.7](https://www.renesas.com/en/document/mah/sh7750-sh7750s-sh7750r-group-users-manual-hardware).

`sq_wait()` uses volatile stores to both queues. It waits for submitted bursts,
not unsubmitted data, and overwrites one word in each queue. Call it while still
holding ownership when completion is needed before handing ownership away.
`sq_unlock()` is not an implicit completion fence or cache-coherency operation.
RAM destinations still require the appropriate cache maintenance by the caller.

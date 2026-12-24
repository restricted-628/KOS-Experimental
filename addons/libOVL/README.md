# libOVL — fixed-slot resident overlays

Optional `libOVL.a` loads `DCo@` packages with ELF or compact payloads produced by
[`utils/kos-overlay`](../../utils/kos-overlay). The bounded software milestone
passes host and emulator tests; physical Dreamcast validation remains open.
It is deliberately not included in default addon discovery. Build explicitly
with `make -C addons/libOVL` in the selected KOS environment, then link
`-lOVL`. Public declarations are in `<kos/overlay.h>`.

## Packaging contract

Build each member with `dco_pack.py` or `project.py`. Keep the trusted
identity in the resident program. The packer checks the linked code, serialized
descriptors, entry and hook tables. Build banks with `bank.py` and compile
the matching generated directory into the game. The default SH-4 build trusts
those decisions. Rebuild libOVL with `-DKOS_ASSET_CHECKS=1` to repeat layout,
hook coverage, dependency and padding checks while diagnosing a build.

The loader still bounds reads, writes and allocations before verification.
It checks the selected slot, VM permissions, actual transfer results and
SHA-256 identity. A damaged reserved field can therefore fail at the digest
check after retirement. Bank digests cover encoded bytes only. Release builds
ignore unused sector padding.

## Supported scope

The established profile uses one caller-reserved P1 RAM slot, 32-byte aligned and
at most 1 MiB. Prove reservation in the linker map before the heap boundary,
below the kernel-stack reserve, and outside all resident code, data, stacks and
other slots. Address validation does not reserve memory. Each member uses
a fixed link address. The [project tools](../../utils/kos-overlay) support
named resident imports, token-scoped member exports and freestanding C++
startup and teardown. Relocation, TLS, exception unwinding and automatic
dependencies between independently replaceable members remain unsupported.

For the optional translated consumer, create explicitly with
`ovl_slot_create_vm(space, &options, &slot)`. It owns a `vm_exec` reservation at
the fixed execution address, rather than treating that address as caller RAM.
Profile 2 requires 4 KiB base/size alignment and at most 1 MiB wholly inside the
VM arena. The space, context and ASID outlive the slot. Profile/backend mismatch
refuses during preparation, before unloading the old image. P1 calls retain
their original meaning; no automatic selection, relocation or demand paging.

Keep the application's coherent selected context continuously stable across
all live translated uses on all carriers, including suspended returns and queued
or escaped callbacks. Acquire uses Kernel's context check before returning a
view; it is not an enforced lease and adds no resume/inner-loop check. Resident
observers must not change selection. All controls and arguments remain directly
mapped and physically disjoint from managed backing; numerical P0/P1 addresses
cannot prove that physical exclusion.

Use `ovl_load_memory()` for an immutable, complete package already held by
the application, including a member extracted from an archive. Retain the
source through return and keep it physically separate from the destination.
The loader reads the buffer directly without allocating a disc staging buffer.

For `ovl_load()` the source is immutable regular `/cd` content on the direct ISO9660 backend.
Keep the mount, media, backend and VFS lifetime stable until return. Do not
perform global descriptor teardown, foreign error wakes or forced carrier/fiber
destruction. These restrictions ensure the private descriptor reaches detach;
a backend close error then consumes it and is reported without retry.
Reads are synchronous and block the carrier; there is no cancellation or total
deadline, implicit executor, ROMFS dependency, or competing DMA scheduler.

## Use and residency

1. Create with `ovl_slot_create()` for P1, or explicitly `ovl_slot_create_vm()`
   for translated ownership, then load using trusted resident expected
   package length and SHA-256. Expected identity is not read from the package.
2. Zero-initialize a stable resident `ovl_token_t`; acquire before exposing the
   view's entry/data pointers. Invoke the `int(void *)` entry from a resident
   wrapper with an explicitly compatible resident service context.
3. Retain the token across yields, preemption, resident helper calls and all
   return paths. Escaped data/callback users need their own residency through
   final callback return/deregistration. No overlay IRQ handlers.
4. Release from resident code after final return. Do not copy/move/edit live
   tokens or reuse storage while old borrowers/API callers remain.
5. Unload after all tokens retire. Destroy only when EMPTY and after externally
   joining all API callers/waiters; destroy is not a join primitive.

The optional resident observer is a normally returning notification only. It
cannot write/execute the closed slot, perform a nonlocal exit, or wait for its
own operation. Same-slot API calls during notification return `EBUSY`.
All APIs require thread context with interrupts enabled and permit short locks
and allocation; they are not usable under SQ/allocator/provider hooks.

## Member lifetime

After verification, BSS clearing, source close and cache publication, libOVL
signals the debugger, runs initializers in table order and notifies the observer.
Only then can an acquisition succeed. On retirement it runs finalizers in
reverse order before debugger removal and the unloaded notification. Both
tables are copied into resident memory before the first call. The snapshot
checks live addresses for slot bounds and instruction alignment.
A failed replacement after finalization leaves the slot empty. Cleanup retries
cannot rerun destructors.

Hooks must return normally, keep the selected VM context stable and leave
no outstanding work or references into the slot. They run on the calling
thread with admission closed. Same-slot operations return `EBUSY`. Keep a
token live for every pointer obtained from `dco_project_symbol()`.

## Replacement and failure

Admission closes while a load owns the operation. Live tokens or another
operation return `EBUSY` without changing the current image. Generation changes
only on successful publication; exhaustion returns `EOVERFLOW`, never wraps.

| Failure stage | Existing image |
| --- | --- |
| Allocation, open, size, header or descriptor preparation | Preserved |
| After unloaded notification, including first read failure | EMPTY |
| Digest or source close failure after retirement | EMPTY |

For VM slots, EMPTY execution admission does not mean backing is retired. A
failed abort/retirement retains its sole handles, closes admission and refuses
load/destroy. Retry `ovl_unload()` until it succeeds; retries do not duplicate
the unloaded notification. Never discard the slot on error. The original load
error and source-close error remain distinct; `ovl_unload()` reports its cleanup
error directly. Successful destroy then releases the empty VM reservation.

No failed load publishes an entry. The result reports primary error, source-close
error separately, and whether the new image was admitted. Old bytes can remain
in an EMPTY slot; their presence is not execution permission.

The loader retains/hashes the exact checked prefix, consumes the payload
once, hashes **all** stored bytes (including ELF metadata for ELF payloads), scatters admitted
initialized spans and zeros exact BSS tails. Reordered/shared source extents
are allowed. Packaging rejects overlapping destination spans. After digest verification
and close, the P1 loader synchronizes the full slot before startup. I/O, allocation, free and observers run outside the mutex.

The VM path prepares a copied page plan before the unloaded notification, then
begins irreversible replacement. It scatters and zeros through synchronous
`vm_exec_write/zero`, never by dereferencing the execution VMA or passing backing
to VFS/DMA. Whole-package verification and private close precede executable
publication. It reuses Kernel cache/TLB retirement instead of P1's full-slot sync.
The page-plan scratch is bounded to 256 bytes for a 1 MiB slot; Kernel-owned
backing/table/metadata and failure-held resources add to the costs below.

Each active disc load needs 32 KiB of aligned staging. Each image with hooks
also needs four bytes per table entry until retirement, with both generations
charged during preparation. Allow for bounded local
prefix/descriptors/hash state and small slot metadata. Tokens are caller-owned;
there is no whole-image staging or allocation per nested call. This excludes
VFS/ISO9660/driver buffers, thread/fiber stacks and caller data. Full-slot cache
synchronization masks interrupts; the cap is not a measured latency guarantee.
SHA-256 binds content identity, not executable safety or authenticity.

## Resource banks

Include `<kos/ovl_bank.h>` for independent, data-only banks. The linker can
omit this object in a plain overlay program. Build the [resident directory](../../utils/kos-overlay/README.md#resource-banks)
with the game. Allocate a stable, zeroed group, tokens and bank pointers.
Serialize access on one ordinary thread. Keep the ISO mounted on the direct
backend and exclude unrelated device transfers such as Holly readback.

1. Call `ovl_bank_prepare_async` with a dedicated `/cd/` path. Metadata lookup,
   open and reservations run synchronously. The budget covers bank structures,
   CPU data and peak scratch. Add allocator overhead, stacks, resident catalog,
   application records and driver storage separately. Existing banks count
   against the game's total budget. Insufficient capacity leaves A active.
2. Pump `ovl_bank_poll` until it returns 1. A zero means work remains.
   At most one read per bank is outstanding. The verification budget bounds
   digest input per poll. Decode and staged upload run per asset. Split large
   assets if that work would exceed a frame. `ovl_bank_prepare` pumps to completion.
3. At a scene boundary save A's pointer and activate B. Acquire a token before
   resolving IDs with `ovl_bank_get`. Keep it stationary through the last CPU,
   callback or DMA use, then release it. Old tokens still resolve A. Never store
   VRAM addresses in a recipe. A package view is inert. Pass its bytes and
   separate trusted package identity to `ovl_load_memory` while holding the
   token. Same-slot executable replacement retains its own quiescence rules.
4. Cancel abandoned prefetches. Retire every non-null output, including failed
   preparations. Keep pumping retirement after EAGAIN for device ownership or
   EBUSY for active readers and scene pins. On shutdown deactivate the current
   bank first. Only a cleared pointer confirms release. For drain-first
   replacement deactivate and retire A before preparing B. Failure then
   leaves no active bank.

See the [bank example](../../examples/dreamcast/pvr/overlay_banks) for
simultaneous generations, a suspended borrower and texture compaction.

## Validation

From `utils/kos-overlay`, run `python3 -B check_runtime.py` for actual addon C
under host OS/I/O shims with ASan/UBSan at `-O0` and `-O2`. The optimized
suite also models the default SH-4 asset policy. Only the SH-4 SR read
is replaced in runtime source; state machine, parser, hash and cleanup compile
unchanged. Host `mmap` supplies a non-executable P1-address buffer; no SH-4 bytes
are executed. Coverage includes preparation preservation, destructive failures,
close errors, partial reads, identity, exact BSS, tokens, hook/thread interleaving
and 32 KiB crossings. SHA is checked against Python `hashlib`, including padding
boundaries and a million-byte message. Parser mutation testing is not exhaustive.

The original [`basic/overlay` example](../../examples/dreamcast/basic/overlay)
proves its resident linker reservation and loads two real fixed-linked members
through direct `/cd`. Flycast interpreter and dynarec checks cover the following behavior.
Fiber suspension retains residency, escaped
references block unload, replacement resets BSS, preparation failure preserves
the previous image, and digest failure after retirement leaves EMPTY.
Member B also exercises a C++ object, a resident import and named exports.

Physical hardware/cache/timing tests remain open, as do hardware boot/shutdown
and measured stack/memory high-water marks. The REIOS fixture does not establish
those properties. No shared Kernel, Fibers or Storage interface is changed.

The VM consumer also passes actual-loader host fault injection against a modeled
VM boundary, including PREPARED abort followed by held retirement/retry. The
separate [`basic/overlay-vm` fixture](../../examples/dreamcast/basic/overlay-vm)
executes translated packages in the strict MMU build of Flycast with the
interpreter and dynarec. It covers A/B/A backing changes,
page/staging crossings, independent-carrier preemption, suspended fiber returns,
retained yielding callbacks, context admission negatives and actual-VM cleanup
with link-time fault injection. Its README records the component memory costs
and distinguishes injected failures from physical failure modes. Neither suite
closes the hardware or whole-system high-water gates above.

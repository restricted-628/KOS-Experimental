# Earlier verification records

These reports describe the individual revisions and configurations tested at the time. For current behavior see the [manual](../README.md).

## Workqueue jobs and cancellation

### Regression coverage

`examples/dreamcast/basic/threading/workqueue-safety` verifies active-callback
cancellation, racing periodic requeue suppression, duplicate rejection,
self-cancel deadlock detection, ordinary periodic self-requeue, deadline
ordering, long-deadline handling, and post-shutdown admission rejection.
It also checks callback-initiated stop, self-destruction rejection, two external
killers waiting for an active callback, discarded pending jobs, and a cleared
thread handle after joining.

`utils/workqueue-test` compiles the production implementation with pthread
shims. It adds IRQ-context rejection, worker-creation failure, exact single-join
accounting, and injected join failure followed by retry without freeing live
queue storage. GCC 14 GNU17 and strict C23, plus Clang GNU17 ASan/UBSan, pass.

The full SH-4 GCC 16.2 build and the target probe build pass. The target probe
passes in Flycast interpreter and dynarec modes. Host shims do not prove SH-4
ABI behavior, and emulator tests do not establish hardware I/O shutdown safety.

## Deferred VBlank callbacks

### Regression coverage

The host suite in `utils/fiber-vblank-test` executes production code, checking
priority ties, capacity, failed-start retry, coalescing, saturation, reentrancy,
IRQ/main-fiber rejection, callback stop, destruction barriers, and allocation
balance. The target examples pause an earlier callback across several real
VBlank interrupts and verify order `13241324`, two batches, coalesced frame
counts, and orderly teardown. Emulator execution is not hardware timing proof.

## ASIC event ownership

### Validation

`utils/asic-event-test` compiles the production ASIC implementation against a
simulated register block and worker/IRQ boundary. It verifies claim admission,
masking, release, stale-token rejection, legacy exclusion, dispatch accounting,
threaded-handler self-removal protection, and shutdown cleanup.

`examples/dreamcast/basic/asic-event-claim` provides a target-side smoke test
for claim, status, mask, unmask, and release on an error event, with disc
initialization disabled so the existing driver does not already own it.

## Exclusive TMU1 ownership

#### Validation snapshot (2026-09-24)

- 38,672 host checks pass GCC 14 GNU17/strict C23, Clang strict C2x and
  Clang GNU17 ASan/UBSan. Both pre-fix negative controls fail as expected.
- Narrow SH-4 GCC 16.2 SDK build, four focused driver/example -Werror builds
  and nine generated API exports pass inspection. The narrow gthr header
  required a local explicit-C compile workaround, not a source change here.
- TMU1 target probe passes interpreter/dynarec on the narrow branch, integrated
  master and both complete fiber bundles (eight runs).
- Existing shared timer-event probes pass both emulator modes on the three
  integrated trees (six runs), retaining lazy worker counts 0,1,0.
- Uptime sampling and primary scheduler-timer source compare byte-identically
  with upstream. No real-console timing, jitter or IRQ-starvation measurements
  are claimed.

### Validation boundary

`utils/tmu-channel-test` compiles the production driver and public timer header.
Only MMIO lvalues, IRQ operations and allocator hooks are substituted. It tests
admission, failure cleanup, old-state restoration, legacy exclusion, callback
self-stop, IRQ-context release rejection, running-start idempotence, all five
divisors, overflow, and modulo elapsed counts. A host-only 128-bit oracle checks
conversion arithmetic independently. The register arrays are not a cycle-
accurate timer, do not implement hardware UNF write semantics, and do not prove
IRQ delivery latency or physical clock frequency.

The `basic/threading/tmu1-channel` target probe generates an actual pending
underflow, checks rejection, receives ten periodic callbacks, stops in the
callback, restores the previous stopped state and exercises legacy use again.
It needs exclusive access to an initially unused TMU1. Emulator and physical
hardware results must be reported separately; physical timing remains open.

## VBlank callback ordering and removal

### Validation

`examples/dreamcast/basic/threading/vblank-priority` verifies priority order,
newest-first priority ties, legacy FIFO order, self-removal, and continued
dispatch. The host-side
VBlank list test executes the production implementation with instrumented
allocation, verifying that self-removal and deferred reclamation never call the
allocator from interrupt context.

## Caller-backed independent heaps

### Validation

`utils/mm-heap-test` executes the production allocator with deterministic and
randomized allocation, resize, coalescing, alignment, statistics, overflow,
and invalid-pointer cases. `examples/dreamcast/basic/independent-heap`
demonstrates two separately budgeted heaps using the public API.

The separate white-box corruption test uses the production implementation and
checks twelve damaged-block layouts across seven public operations. It checks
that rejection does not modify block/payload storage; ASan/UBSan checks include
one-past-end and truncated successor headers. Host mutexes are pthread shims,
not proof of KOS scheduler behavior. Physical-hardware timing remains untested.

### Contribution boundary

`pr/independent-heaps` is based directly on current upstream, with no graphics,
fiber provider, SH4ZAM, cache/MMU policy, codec or private reference dependency.
It adds the allocator, public API, eight dynamic exports, tests and examples.
It does not replace malloc or change boot-time allocation policy.

#### Validation snapshot (2026-09-24)

- Host production tests pass GCC 14 GNU17 and strict C23, Clang strict C2x,
  and Clang GNU17 ASan/UBSan. Randomized testing performs 20,000 operations;
  four pthread workers each perform 5,000 allocation/resize/free iterations.
- Corruption suite: 12 cases, 264 assertions, seven public operations.
  The pre-fix validator fails ASan on the terminal one-past-end successor.
- SH-4 GCC 16.2 narrow SDK build and focused allocator/example -Werror builds
  pass. Eight public definitions and generated export entries were inspected.
- The KOS-thread probe passes Flycast interpreter and dynarec on the narrow
  branch, integrated master and both complete fiber bundles:
  `HEAP-SAFETY: PASS threads=4 iterations=512 isolation=2`.

No physical-hardware performance result is claimed. The narrow upstream gthr
header build required a local explicit-C compile workaround; no unrelated
toolchain rule change is included in this contribution.

## Cache ranges and aliases

### Validation

`examples/dreamcast/basic/cache-safety` verifies P2 write-back and purge, the
write-back portion of instruction-cache synchronization through a P2 alias,
zero-length operations, and deliberately wrapping ranges. Success prints:

`KOSCACHE alias=1 overflow=1 area=1`

Compilation verifies the C and SH-4 assembly interfaces. Emulator and physical
hardware execution remain separate runtime gates because cache behavior cannot
be established by host-side tests.

`utils/cache-range-test` compiles the actual arithmetic helper shared by the
production header. It covers zero length, endpoints, line rounding, alias
selection, area crossing and wraparound. Its separate 32-bit register model
interprets the production instruction-cache assembly's entry path up to the
P2 jump, rejecting unsupported instructions. It does not simulate cache tags,
MMIO, instruction timing or full MMU translation. The pre-fix assembly fails
this model's new cross-area regression.

With the normal KOS environment, `make -C utils/cache-range-test codegen-test`
compiles runtime-argument range probes and checks SH-4 GCC's generated bounded
OCB loops for repeated alias masks. This is a compiler regression check, not a
physical-hardware timing or throughput measurement.

#### Upstream contribution boundary

`pr/cache-range-safety` is based directly on upstream and changes only range
admission, alias handling, contracts and tests. It preserves upstream's current
volatile assembly and per-line memory operands; no blanket memory clobbers are
added. It adds no thread, heap allocation, cache mode or MMU-default policy.
The integrated fork's physical-tag scans and MMU page retirement are separate
work, not part of this branch. Store-queue ownership is also a separate topic.
ICINDEX/OCRAM/OCINDEX mode-specific maintenance is not validated by this slice.

Public architecture reference: the
[Renesas SH7750 family hardware manual, sections 3.3 and 4](https://www.renesas.com/en/document/mah/sh7750-sh7750s-sh7750r-group-users-manual-hardware)
describes direct P1/P2 aliases, translated regions and cache operations.

#### Validation snapshot (2026-09-24)

The arithmetic suite passes 205,957 checks with GCC 14 GNU17/strict C23,
Clang GNU17/C2x and ASan/UBSan. The assembly entry-path model passes 40,480
cases. SH-4 GCC 16.2 builds and object-code inspection pass. Flycast interpreter
and dynarec execute the smoke probe on the narrow branch, integrated master,
and both complete fiber bundles; bundle audits still find one fiber provider.
Physical cache behavior, mode-specific indexing and general translated-MMU
execution are not established by these results.

## Whole operand-cache maintenance

### Validation

`make -C utils/cache-whole-test test` executes the production assembly in a
limited register/MMIO model. Its 128 cases cover all OIX/ORA combinations,
valid/invalid and clean/dirty entries, physical tags, undefined read bits,
writeback side effects, OCRAM exclusion, SR restoration and P2 return spacing.
This is not a full CPU, cache pipeline, SDRAM or timing model.

In the integrated fork, pass `kernel/arch/dreamcast/kernel/cache.s` as a second
argument to `asm-scan-test.py` to run 64 additional physical-page cases.

`examples/dreamcast/basic/cache-whole` checks four public/indexed operations
against a 16 KiB RAM buffer, with MMU off/on and ASID 7, over 16 cases. Build
and run at both normal optimization and `-Os` to cover both public purge
paths. It refuses preselected OIX/ORA modes and never enables them. The marker
`CACHE-WHOLE: PASS cases=16 mmu=2 words=65536 modes=unchanged` is a RAM smoke
result, not proof of real cache tags, hardware writeback, translated mappings,
or stock/modded Dreamcast compatibility. Physical mode-specific tests remain
required; emulator memory can appear coherent without emulating the cache.

## Cache-mode transitions

### Validation

Run `make -C utils/cache-transition-test`. The limited register/MMIO model
executes the production helper and checks old-layout retirement, dirty-line
ordering, exact requested bits plus OCI, one protected CCR read/write, full
tag invalidation, SR/callee-register preservation, and return spacing. Built-in
negative controls reject missing exclusion, missing OCI and incorrect old-mode
selection. It is not a cycle-accurate CPU or cache model.

The standalone `examples/dreamcast/basic/cache-transition` probe checks dirty
ordinary RAM and both OCRAM banks across mode changes. It takes ownership of
all scratchpad storage and must not run alongside other OCRAM users. A passing
emulator run is only an emulator regression result. Physical Dreamcast tests
remain necessary for scratchpad retention, bus/cache behavior and timing.

## Instruction-cache range maintenance with IIX

### Tests

- `make -C utils/icache-iix-test test` executes both production routines in a
  register/MMIO model: 16,848 cases spanning normal/IIX modes, both halves,
  bit-12 disagreement, 4 KiB/8 KiB/32 MiB boundaries, P2 normalization, invalid
  ranges, writeback order, mode-read count, P2 execution and saved state.
- Existing `utils/cache-range-test` covers range arithmetic and preflight.
- `examples/dreamcast/basic/icache-iix` seeds synthetic IC tags, invokes the
  production routines from P2, checks all 256 validity bits, clears the test
  tags and restores CCR. All 36 cases pass in Flycast interpreter and dynarec.
  Only invalidate tests use the A25 RAM mirror; sync uses ordinary backed RAM.

The target probe deliberately invalidates the whole instruction cache during
setup/cleanup. It never executes the synthetic entries. Model/array results
are not proof of hardware instruction-fetch coherence, timing, general MMU
translation, 32 MiB mod compatibility, or a performance gain. Those gates stay
open until measured on appropriate hardware.

## Store-queue ownership and MMU safety

### Validation

`utils/sq-test` compiles the production C driver with host mutex/MMU substitutes
and mapped fake register/queue memory. It checks failure paths, ownership,
recursion, mapping restoration, MMU-mode mismatch, QACR boundary batching, and
volatile completion stores. It does not simulate bus timing or real MMU/cache
behavior. Its mutex fake rejects contention instead of implementing scheduling.
No checks or memory clobbers are added inside the burst loops.

The `examples/dreamcast/basic/sq-safety` target probe exercises both MMU states,
recursive restoration, and both copy-alignment paths across the 1 MiB boundary.
The artificial 64 MiB crossing is host-only: adjacent external regions are not
interchangeable RAM on a real Dreamcast. Physical hardware remains a required
validation gate.

This extraction deliberately excludes fiber hooks, default-MMU policy, cache
mode policy, and the larger MMU/TLB retirement series. The integrated providers
retain their existing cooperative-switch ownership guard.

The caller audit adds failure handling to the direct PVR, SPU, stereo-split,
and example acquisitions. The follow-up stereo-split mapping, sample-order,
and tail corrections are described in [stereo SQ uploads](../manual/audio.md#stereo-pcm16-sq-uploads).

Recorded validation (2026-09-24): 2,097,250 host checks pass with GCC 14
GNU17/strict C23, Clang GNU17/C2x, and Clang ASan/UBSan. Replacing the boundary
calculation with the old fixed-size batch makes the boundary regression fail.
SH-4 GCC 16.2 kernel/probe builds and Flycast interpreter/dynarec runs pass
on the narrow and integrated trees. These are not physical-hardware results.
Modified zclip/YUV example objects compile; the Parallax example cannot be
compiled locally without its external `plx/matrix.h` dependency.

## Checked MMU page lifetime

### Validation and limits

`utils/mmu-page-test` compiles the production table-management section with the
real public header. Allocation/IRQ/cache/TLB effects are test substitutes.
It checks allocation rollback, invalid inputs, cross-table mapping, precompiled
PTEs, inactive-context retirement, cache-policy atomicity, reclamation, active
destruction, both legacy signatures and static-map validation/capacity. Static
mapping uses substitute MMIO/TLB-load hooks; it does not compile or model the
exception handlers, copy helpers or hardware instruction timing.

`utils/mmu-tlb-test`, `utils/itlb-reset-test` and `utils/cache-whole-test` cover
production assembly with bounded register/MMIO models. The cache model accepts
`cache.s` as its second argument to exercise the physical-page scan as well.

Target companions are `basic/mmu/tlb-asid`, `basic/mmu/itlb-reset` and
`basic/mmu/mapping-safety`. The mapping probe reports `translation=0` or `1`;
zero is structural coverage only, not evidence of translated data access.
The full ITLB probe remains strict; see [ITLB verification](#itlb-reset-entry-selection) for Flycast's data-array-2
read limitation and its explicitly limited two-array test mode.

Hardware fault-time register preservation, dirty colored-page retirement,
cache/TLB timing and 32 MiB mod behavior remain unverified. This branch makes
no OCINDEX workspace, decoder compatibility or performance claim.

## ITLB reset entry selection

### Validation

`make -C utils/itlb-reset-test test` executes the production reset assembly in
a limited register/MMIO model. It models ignored-bit aliases, checks exactly
one zero write per slot per array, P2 entry/return spacing and callee-saved
registers. All sixteen initial validity masks are covered. Restoring the old
stride must fail with slots 1–3 still populated. Unknown instructions fail.

`examples/dreamcast/basic/mmu/itlb-reset` is a standalone target probe, not a
library to run beside active MMU clients. It seeds all four slots across all
three arrays, then checks every defined field after reset. It also verifies
an unrelated UTLB sentinel and PTEH remain unchanged. IRQs are excluded during
each case, all sixteen validity masks are tested, and reserved read bits are
ignored. Test array access runs in P2. No translated pointer is dereferenced.

The installed Flycast's data-2 reads returned data-1 contents during initial
validation. This is consistent with `ReadMem_P4`'s F3/F7 cases in
[Flycast revision 869038f4](https://github.com/flyinghead/flycast/blob/869038f40ac8cddc7741c3a35d545de057cc0dd5/core/hw/sh4/sh4_mmr.cpp),
which do not distinguish the two data arrays on reads, although writes do.
The default probe therefore fails its data-2 seed check on this runtime.
For an explicitly limited emulator test, rebuild with
`KOS_CFLAGS += -DITLB_RESET_VERIFY_DATA2=0`. Its success marker says
`arrays=2 ... data2=0`; it does not validate attribute readback or attribute
clearing. Do not use that build for the full hardware-validation claim.

Passing the model, target build or emulator probe does not establish physical
timing, general P0 translation, cache coherency, OCINDEX or 32 MiB compatibility.

## Filesystem and handler lifetime

### Validation

`utils/nmmgr-lifecycle-test` compiles the production name-manager and export
sources with pthread-backed lock/condition shims. GCC 14 GNU17 and strict C23
(`-pedantic -Werror`), and Clang GNU17 AddressSanitizer/UndefinedBehaviorSanitizer
pass: lookup/release, duplicate paths, alias retention, blocking drain, timeout
unpublication/retry, injected spurious wakes, wrong export type and static
exception-address lookup.

The fresh full SH-4 GCC 16.2 SDK build and focused `-Werror` recompiles of all
15 changed production translation units pass. The `-Werror` target probe in
`examples/dreamcast/basic/fs-lifetime` exercises actual KOS threads, semaphores,
VFS, name manager, and a generated public ROMFS fixture in Flycast interpreter
and dynarec modes. It checks a parked read racing close/unmount, a parked stat
holding removal, self-duplication, descriptor exhaustion/failure ownership,
shutdown admission, and a real ROMFS unmount waiting for read/final close.
Both emulator modes pass all 1,078 checks (most exercise descriptor exhaustion).
It does not validate every global shutdown path or physical storage transport.

The probe writes directly to the debug console because the shutdown-admission
test intentionally closes stdout. Normal `printf` would hide its final result.

## Disc backend selection

### Validation

`examples/dreamcast/cdrom/backend-defaults` checks the filesystem default,
explicit BIOS selection, initialization reset, range backend identity, and
staged-constructor dispatch. Link-time spies replace session submission so
this probe issues no staged read and claims no physical transport validation.
`direct-iso9660` now tests `/cd` without explicitly selecting direct first; its
full I/O test requires a suitable self-boot disc image.

For this patch, the full SH-4 GCC 16.2 kernel/addon build and the three affected
example links passed. The 14-check routing probe passed with Flycast v2.7 in
both interpreter and dynarec modes. The pure SPI packet tests passed with GCC
14 GNU17/C23 and Clang ASan/UBSan. The full self-boot ISO9660 I/O test and
physical-drive tests were not run for this policy change.

The follow-up seek/typed-status routing pass adds
`examples/dreamcast/cdrom/convenience-routing`. All 54 checks pass in both
Flycast interpreter and dynarec modes, including explicit BIOS paths,
submission failures without fallback, Q-channel decoding, and error/sense
translation. The 14-check default probe and four-case G1 ownership probe also
pass in both modes after relinking. The full SH-4 GCC 16.2 build, both affected
driver units with `-Werror`, and the request/CDDA-status example builds pass.
These routing tests use transport spies; live mixed-backend playback and
physical-drive behavior remain untested in this pass.

The subsequent status/TOC pass expands that probe to 128 checks, passing in
both Flycast modes. The original defaults and G1 ownership probes still pass
in both modes. The full SH-4 build, `cdrom.c` and `fs_iso9660.c` with `-Werror`,
and 14 disc example rebuilds pass. Named BIOS exports are generated in both
the symbol table and export stubs. Actual ISO9660 mount/read and live metadata
transport behavior were not exercised by these transport-spy tests.

The BIOS read/mode boundary pass adds `bios-read-contract`: 151 checks pass in
both Flycast modes, covering the explicit APIs and temporary generic aliases,
failed mode/query state preservation, cooked/raw async byte accounting,
17-sector submissions, and BIOS reinitialization. The 128-check convenience,
14-check defaults, and four-case G1 probes also pass in both modes. The full
SH-4 build, three affected driver units under `-Werror`, and ten existing disc
example rebuilds pass; the new probe also builds and links. Firmware and queue
spies mean this does not prove actual raw data transfer or DMA completion.

The raw PIO pass adds `direct-raw-pio`, compiling the production direct driver
with substituted MMIO accesses. Its 90 checks pass in both Flycast modes:
cooked/raw packets, multi-phase transfers, exact byte counts, short/oversized
responses with destination guards, invalid-input rejection, and G1 release.
DMA/range/session rejection of the PIO-only format is also covered. The full
SH-4 GCC 16.2 build and the direct driver under `-Werror` pass, as do the SPI
packet tests under GCC 14 GNU17/strict C23 and Clang ASan/UBSan. These simulated
register tests do not prove physical raw-sector contents or drive timing.
After relinking, the BIOS read, convenience-routing, default-selection, and
G1 ownership probes still pass all 151/128/14/4 checks in both Flycast modes.

The even-count raw DMA pass adds `direct-raw-dma`. Its 1426 checks pass in
both Flycast modes using the production driver with simulated registers,
cache operations, IRQ clients, queue submission, and SRAM leases. Coverage
includes every even raw count from 2 through 16, both completion-event orders,
exact byte/protection/cache ranges, cooked-format preservation, short-DMA
failure, odd/invalid input rejection, memory limits, deferred execution,
pre-command cancellation, progress, and SRAM lease sizing/failure/release.
The full SH-4 GCC 16.2 build, direct driver and new probe under `-Werror`,
eight existing example rebuilds, and GCC 14 GNU17/strict C23 plus Clang
ASan/UBSan packet tests pass. Payload writes and physical DMA timing are not
simulated by this probe; actual raw-disc comparisons remain outstanding.
After updating the former all-raw-DMA rejection checks to odd raw counts,
the 90-check PIO probe passes in both modes. The prior BIOS read, convenience,
defaults, and G1 probes also pass all 151/128/14/4 checks after relinking.

The whole-range PIO pass expands `direct-raw-pio` to 304 checks, passing in
both Flycast modes. The production driver is exercised across 17/32/33-sector
boundaries with exact packet FAD/counts, buffer offsets and guards, odd raw
tails, short/oversized middle and final responses, and no command after an
error. A driver-local simulated clock verifies decreasing G1 lock budgets,
one shared absolute deadline, and partial-byte accounting when time expires
between commands. Size multiplication and pointer-wrap rejection precede I/O.
The full SH-4 GCC 16.2 build, driver and PIO probe under `-Werror`, nine existing
example rebuilds, and GCC 14 GNU17/strict C23 plus Clang ASan/UBSan packet
tests pass. These are simulated transport tests, not physical-drive evidence.
After relinking, the DMA, BIOS read, convenience, defaults, and G1 probes
also pass all 1426/151/128/14/4 checks in both modes.

The queued whole-range DMA pass adds `direct-dma-chain`: 320 checks pass in
both Flycast modes using the production direct driver and request engine,
with a simulated physical transfer and clock. Coverage includes cooked and
even-count raw chains, exact segment offsets/counts and payload guards,
tail-requeue fairness, partial failure, queued/active cancellation, a shared
deadline excluding initial queue residence, invalid continuations, and
metadata reclamation before callbacks. Admission/allocation failures issue
no physical command. No payload staging or implicit PIO/BIOS fallback is used.
The full SH-4 GCC 16.2 build, three driver units and the new probe under
`-Werror`, ten existing example rebuilds, and GCC 14 GNU17/strict C23 plus
Clang ASan/UBSan packet tests pass. After relinking, the PIO, bounded DMA,
BIOS read, convenience, defaults, and G1 probes pass 304/1424/151/128/14/4
checks in both modes. The bounded DMA probe now rejects 18-sector reads
only through the synchronous API, since queued reads support chaining.
These tests do not establish physical-drive payload, cache, IRQ, or timing
correctness; hardware validation remains outstanding.

The synchronous whole-range DMA pass expands `direct-raw-dma` to 3346 checks,
passing in both Flycast modes. Simulated MMIO verifies 17/18/32/33/34-sector
reads into cached/uncached RAM and PVR RAM, exact per-command FAD/count/buffer
and cache ranges, partial middle/final failures, G1 reacquisition failure,
and one absolute deadline with decreasing lock budgets. Complete destination,
pointer/size arithmetic, and FAD-span rejection precede I/O. GAPS retains its
bounded contract. The full SH-4 GCC 16.2 build, driver and DMA probe under
`-Werror`, ten other example rebuilds, and GCC 14 GNU17/strict C23 plus Clang
ASan/UBSan packet tests pass. Queued DMA, PIO, BIOS read, convenience, defaults,
and G1 probes still pass 320/304/151/128/14/4 checks in both modes. Payload
writes and real bus timing are not simulated by the MMIO probe; no physical
DMA/cache/IRQ or drive-support claim follows from these results.

The explicit queued-PIO pass expands `direct-raw-pio` to 776 checks, passing
in both Flycast modes with production PIO transport logic and the real request
worker/callback lifecycle. It covers cooked/raw and odd-count reads, partial
and overflow progress, cancellation before execution and between commands,
initial-queue-time exclusion, shutdown rejection, and destination guards.
Custom executor progress metadata is now initialized at submission; previously
the shared progress helper clamped partial results to an empty segment. The
DMA-chain probe's 334 checks include synthetic custom-executor partial-error
and capacity-clamp cases through the production request layer. These cases
test accounting, not a physical bounded-DMA command.
The full SH-4 GCC 16.2 build, both affected driver units and probes under
`-Werror`, nine other example rebuilds, and GNU17/strict C23/Clang sanitizer
packet tests pass. The PIO API is present in the kernel and export stubs.
Existing DMA, BIOS read, convenience, defaults, and G1 tests still pass
3346/151/128/14/4 checks in both modes. Simulated registers and payloads do
not establish physical media, cache, IRQ, recovery, or throughput behavior.

The generic read/format/reinitialization routing pass adds `read-routing`:
247 checks pass in both Flycast modes. Production wrappers are checked with
transport/submission spies for supported and rejected layouts, captured format,
independent BIOS and filesystem selection, no per-read probing, failed-selection
preservation, reset/probe error-source mapping, direct-only PIO/DMA dispatch,
and nonzero async timeout policy. Explicit BIOS regression coverage remains
151 checks after replacing its historical generic-alias calls with named BIOS
calls. The 776/3346/334/128/14/4 PIO/DMA/queue/convenience/default/G1 regressions
also pass in both modes. The full SH-4 GCC 16.2 build, affected driver and
routing probes under `-Werror`, eleven other example rebuilds, and GNU17/strict
C23/Clang sanitizer packet tests pass. Boot-format seeding is compiled and
source-reviewed but not exercised by this no-CDROM-init routing probe. Actual
drive reset, live format detection/media changes, boot setup, and physical
transfers still require hardware validation.

The subcode/playback routing pass expands `convenience-routing` to 356 checks,
passing in both Flycast modes. It covers each direct control's timeout and
error/sense mapping, no BIOS fallback, repeat saturation, both play modes,
subcode selector forwarding, and named BIOS controls with direct `/cd` selected.
The 247/151/776/3346/334/14/4 read-routing/BIOS/PIO/DMA/queue/default/G1
regressions also pass in both modes. The full SH-4 GCC 16.2 build, `cdrom.c`
and ten disc probes/examples under `-Werror`, the basic CDDA example link,
and GCC GNU17/strict C23/Clang sanitizer packet tests pass. Named BIOS symbols
are generated in the export table and stubs. These routing spies do not
validate physical playback, subcode contents, drive spin-down, or recovery.

The final legacy-stream naming pass expands that probe to 405 checks in both
Flycast modes, including explicit BIOS PIO transfer/callback cleanup and DMA
submission-error unlock behavior under direct filesystem selection. Symbol
inspection confirms that the five removed singleton names are absent from
the rebuilt kernel and their BIOS-prefixed replacements are exported.
The full build, all three affected driver/filesystem units under `-Werror`,
and fifteen disc example/probe rebuilds pass. The new direct streaming
example and retained BIOS example are compile/link validated, not live-media
validated; the routing spies do not execute their end-to-end transfer paths.

## Shared G1 bus ownership

### Validation

`utils/g1-bus-test` compiles the production arbiter with simulated task-file,
DMA, ASIC-claim, semaphore, timer, and IRQ boundaries. It covers:

- blocking, try, timed, and interrupt-context ownership behavior;
- exact device selection, DMA-idle waits, and status timeouts;
- partial four-event claim failure and unwind;
- ordered multi-client dispatch and last-client claim release;
- command-INTRQ claim, mask, unmask, dispatch, and release;
- shared DMA status and disable operations; and
- latched-fault wakeup and rejection of all later ownership attempts.

The harness runs with strict warnings and address/undefined-behavior
sanitizers. Physical validation remains required for master/slave settle time,
DMA error signaling, ATA expansion hardware, and concurrent optical/ATA load.

The extracted branch passes GCC 14 GNU17/C23 and Clang ASan/UBSan host lanes,
including a separate failed-master-restoration case. Its full SH-4 GCC 16.2
build passes. `examples/dreamcast/cdrom/g1-command-ownership` links production
command code to firmware/lock spies and passes four ownership cases in both
Flycast interpreter and dynarec modes. These mocked command results do not
establish actual BIOS/drive recovery or DMA fault behavior.

## G2 DMA state and ownership

### Validation

`utils/g2dma-test` compiles the production implementation with simulated DMA,
ASIC, semaphore, cache, MMU, and IRQ boundaries. It covers:

- four-channel and nested PIO lock restoration;
- validation and MMU-aware address handling, including low physical AICA
  addresses and both PVR-RAM apertures;
- cache maintenance in both directions;
- progress, suspend/resume, cancellation, and timed waits;
- blocking completion and same-channel callback chaining;
- generation-specific wait results across chained completion/cancellation;
- failed-stop ownership retention, stale completion IRQ rejection and restart
  after cancellation while suspended;
- partial initialization unwind, IRQ-context lifecycle rejection, and shutdown
  callback suppression.

`examples/dreamcast/basic/dma/g2-state` performs a target-side AICA RAM
round-trip with the existing sound-memory allocator and verifies the terminal
status snapshots and callback chaining. `examples/dreamcast/cdrom/direct-gaps-stage` performs a
serialized disc-to-SRAM-to-system-RAM pipeline when the bridge is available.
Physical hardware validation remains required for suspend latency,
cancellation during bus latency, PVR aperture behavior, cache aliases, and
every external G2 device variant.

#### Validation snapshot (2026-09-24)

The integrated host suite passes 386 checks under GCC 14 GNU17/strict C23,
Clang GNU17/C2x, and Clang ASan/UBSan. SH-4 GCC 16.2 builds pass. Flycast
interpreter and dynarec pass the G2 round-trip/chaining and two SPU lifetime
cases on master and both complete fiber providers; the normal SPU DMA/PIO
round-trip example also passes on master. This does not establish hardware
stop acknowledgement, cache coherency, 32 MiB DMA, or external-device behavior.

## Stereo PCM16 SQ uploads

### Tests

`utils/stereo-sq-test` compiles the production routine against checked fake
SQ/G2 mappings and AICA memory. It covers 2,058 cases, sample values with sign
bits set, every 32-byte length through 16,416, reversed channel placement,
both MMU mapping models, direct aliases, 8 MiB sound RAM, input rejection,
guard bytes, bounded batches, and injected acquisition failures. It is not
a hardware timing, cache, or SH-4 instruction model.

`examples/dreamcast/sound/stereo-sq` runs 32 AICA round trips under MMU-off
and MMU-on, including cross-page destinations, tails, and restoration of an
application-owned outer SQ mapping. It uses generated samples, not private
media or middleware. The README identifies the scratch AICA ranges it writes.

Physical hardware testing remains necessary for FIFO timing, audio playback,
and throughput. The host 8 MiB AICA model is not a 32 MiB Dreamcast RAM-mod
test; those are different memory systems.

Recorded validation (2026-09-24): 9,979,196 host checks pass under GCC 14
GNU17/strict C23, Clang GNU17/C2x, and Clang ASan/UBSan. Separate negative
controls restoring reversed sample pairs and doubled tail offsets fail the
sample checks. SH-4 GCC 16.2 builds and Flycast interpreter/dynarec runs pass
on the narrow and integrated trees. No physical-hardware result is claimed.

## PVR render-ticket contract

### Validation boundary

The focused example alternates texture and framebuffer renders, validates exact
target metadata, waits for the two different terminal stages, checks misuse,
and reconciles the final ticket IDs with the coherent pipeline snapshot. It
passes in both interpreter and dynamic-recompiler emulation. Physical scanout
timing, render-cache visibility, and texture sampling immediately after a real
hardware completion interrupt remain hardware validation items.

## Bounded scrolling tile maps

### Validation

`utils/pvr-tilemap-test` is discovered automatically by the host-test runner.
It checks software-rasterized coverage (not just valid vertex encodings),
negative scroll, all axis-policy combinations, rotation/nonuniform scale,
atlas flips, UV/color interpolation, padded rows, hidden/empty cells, exact
capacity, work limits, arithmetic overflow, alias rejection, and unchanged
outputs on a late malformed reference.

Host tests are separate from the Dreamcast test ELF and visual example.
Physical PVR rasterization, texture filtering, and throughput still need
console measurements; host and emulator success cannot establish those.

## Direct SH4ZAM graphics math

### Prior integration validation

- GCC 16.2 SH-4 KOS build and forced integration-example rebuild: passed.
- All five updated graphics examples build and link.
- GCC 14 GNU17 full host sweep: 68 suites passed initially; the remaining UV
  asset suite exposed a missing software-XMTRX link input in its Makefile.
  After correction, that suite passed on GCC GNU17/C23 and Clang GNU17/C2x.
- Eleven focused suites passed in GCC 14 C23, Apple Clang 16 GNU17, and Clang
  C2x, including camera/compose/stack, collision/animation, geometry, lighting,
  toon, cell, particle, and tilemap tests.
- Eleven focused suites passed Clang AddressSanitizer and UndefinedBehaviorSanitizer:
  camera/compose/stack, collision/animation, deformation, geometry, lighting,
  toon, particle, and tilemap.
- The SH4ZAM source checker and all 11 checker regression tests passed. The
  upstream submodule remains clean at the official v0.9.0 commit.
- SH-4 disassembly retains FIPR/FSRRA instructions. The changed math objects
  have no unresolved legacy `mat_load`, `mat_store`, `mat_apply`, `mat_compose`,
  `fipr`, or `frsqrt` calls. Camera descriptor-builder calls remain intentional.
- Isolated MMU-capable Flycast, 16 MiB: the rebuilt integration test passed
  in both interpreter and dynarec modes, covering XMTRX preservation,
  composition aliasing, skinning, admitted Chunk/wire/modifier/two-volume/
  toon draws, and thread FPU state. Toon and skin demos passed in dynarec mode.
- The lighting regression executable, linked against the new SH-4 library,
  passed in both interpreter and dynarec modes, including the specular test.

Physical Dreamcast performance and precision remain separate validation gates.
No console benchmark or claim of a measured hardware speedup is made here.

## Affine skeletons

### Validation and reproduction

The dedicated suite compares noncommuting, sheared, reflected, translated,
nonuniformly scaled transforms against a scalar multiplication oracle and the
original palette builder over 24 poses. It also exercises existing prepared
skinning, immutable snapshot copies, late singular/overflow errors, non-affine
and NaN rejection, capacity/overlap/size failures, and full XMTRX preservation.
The hierarchy tests compare 24 animated poses against general 4x4 traversal,
with all suppression combinations, hidden nodes, interleaved subtrees, multiple
roots, nonunit quaternions, root shear/reflection, negative/nonuniform and zero
scale. They also cover copied topology, rejected pruning, boundary overlap,
late invalid TRS/overflow, empty publication on failure, workspace reuse, and
compact matrices aligned to four bytes but not eight or thirty-two.
Chunk skinning is compared against the existing prepared consumer over the
same 24 poses, including importer/direct-builder agreement, strided inputs,
in-place operation, repeated/shared spans, zero weights, late invalid sources,
arithmetic overflow, collapsed normals, normalized-to-zero positive weights,
palette version/count/overlap failures, non-affine rejection, and late palette
construction failure without publishing partial output.
The fixed-four tests additionally cover all one-through-four active counts,
noncontiguous active slots, ignored invalid inactive indices, copied source
weights, normalized-to-zero active weights, and failed-plan/count/alignment
admission. Both consumers share palette framing and arithmetic without adding
per-influence calls or validation scans.

Validation recorded across these integration passes:

- Dedicated suite: GCC 14 GNU17/C23, Apple Clang 16 GNU17/C2x, and Clang
  AddressSanitizer/UndefinedBehaviorSanitizer all passed.
- GCC 16.2 SH-4 KOS build, all nine exports, dedicated ELF, and all five scene
  variants built successfully.
- GCC host scene/grid/clipping integration passed its authored geometry,
  normal, lighting, UV, clipping, packet-guard, and failure-cleanup checks,
  including the additional compact-palette grid/clipping variant.
- Isolated 16 MiB MMU-capable Flycast: dedicated ELF passed interpreter and
  dynarec; scene passed interpreter; grid and clipping passed dynarec. These
  establish emulator behavior, not physical-console timing or precision bounds.
- Compact-palette pass: dedicated and 144-frame compact grid/clipping ELFs
  passed both interpreter and dynarec. The default clipping variant passed
  dynarec again. Existing deformation tests passed the four compiler/language
  lanes and sanitizers; Chunk skin asset and skin benchmark regressions passed.
- Fixed-four compact pass: dedicated, deformation, and twelve-case benchmark
  suites passed all four compiler/language lanes and Clang ASan/UBSan. The
  final inlined SH-4 build passed the dedicated suite in interpreter and
  dynarec, plus the benchmark and compact grid/clipping scene in dynarec.
  Both compact influence loops retain six FIPRs without a helper call. The
  public header passed the SH-4 GNU++23 check, and the official v0.9.0 source
  pin and all eleven source-verifier tests passed unchanged.
- Fixed-four rendered comparison: both `pvr/chunk_skin` variants passed GCC
  14 GNU17/C23, Apple Clang GNU17/C2x and Clang ASan/UBSan on host. Both
  built with SH-4 GCC 16.2 and passed 120 rendered frames in Flycast dynarec;
  the compact variant also passed the interpreter. The strict C2x lane
  caught and corrected the example's old alignment-specifier ordering.
  These runs do not establish physical-console correctness or throughput.

```sh
make -C utils/pvr-skeleton-affine-test CC=gcc-14 test
source environ.sh
make -j4
make -C utils/pvr-skeleton-affine-test dreamcast
make -C utils/pvr-chunk-scene-integration-test CC=gcc-14 test
make -C examples/dreamcast/pvr/chunk_scene -j4
```

Run `pvr-skeleton-affine-test.elf` and verify its `RESULT: PASS` line. The scene
executables print `KOSSCENE result=PASS` after their authored pose/render checks.

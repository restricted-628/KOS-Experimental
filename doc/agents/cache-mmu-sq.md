# Cache, MMU, OCRAM and store queues

Task guide for KOS Experimental. Read root `AGENTS.md` first; this is a
routing aid, not permission for broad changes. Owning lane: **Kernel/platform**.

## Scope and entry points

SH-4 cache/TLB maintenance, address aliases, page lifetime, OCRAM and SQ ownership.

- `kernel/arch/dreamcast/kernel/cache.s`
- `kernel/arch/dreamcast/kernel/cache_all.s`
- `kernel/arch/dreamcast/kernel/mmu.c`
- `kernel/mm/vm.c` and `include/kos/vm.h` — resident VM, shared frame pool and file ownership
- `kernel/mm/vm-demand.c`, `vm-io.c` and `vm-process.c` — demand recovery, optional workqueue I/O and private process paging
- `kernel/mm/vm-elf.c` and `include/kos/vm_process.h` — static user text, file views and copy-on-write
- `addons/libLZ4/vm_lz4.c` — optional anonymous swap provider
- `kernel/arch/dreamcast/kernel/itlb.s`
- `kernel/arch/dreamcast/hardware/sq.c`
- `kernel/arch/dreamcast/include/arch/cache_range.h`
- `kernel/arch/dreamcast/include/dc/mmu.h` (legacy `<arch/mmu.h>` forwards here)
- `kernel/arch/dreamcast/include/dc/sq.h`

Relevant existing documentation (dated claims must be rechecked):

- `doc/manual/memory.md`
- `doc/manual/virtual.md`

## Preserve these boundaries

- Keep virtual/physical aliases, translated/untranslated regions and caller ownership distinct. MMU-on does not make every address translated.
- Before changing cache mode, reason from the old layout and retire state without corrupting active OCRAM. Do not treat OCINDEX as locked/general-purpose RAM.
- Mapping removal must cover backing-page cache state and relevant TLB/ASID lifetime; preserve legacy ABI wrappers where required.
- SQ ownership is recursive/serialized state, not just a copy loop. Audit area boundaries, mapping restoration, context switches and error cleanup.

## Coordinate before changing

- IRQ/DMA and direct disc
- Graphics workspace and texture upload
- Audio stereo SQ
- Fiber context

## Validation entry points

Host test directories with inspected Makefile targets:

- `tests/cache-range-test` — candidate `make -C tests/cache-range-test test` in an assigned checkout.
- `tests/cache-transition-test` — candidate `make -C tests/cache-transition-test test` in an assigned checkout.
- `tests/cache-whole-test` — candidate `make -C tests/cache-whole-test test` in an assigned checkout.
- `tests/icache-iix-test` — candidate `make -C tests/icache-iix-test test` in an assigned checkout.
- `tests/itlb-reset-test` — candidate `make -C tests/itlb-reset-test test` in an assigned checkout.
- `tests/mmu-page-test` — candidate `make -C tests/mmu-page-test test` in an assigned checkout.
- `tests/vm-test` — actual VM/MMU production code with host platform substitutes, including executable ownership, publication, context and cleanup failures.
- `tests/mmu-tlb-test` — candidate `make -C tests/mmu-tlb-test test` in an assigned checkout.
- `tests/sq-test` — candidate `make -C tests/sq-test test` in an assigned checkout.

Target/example directories (source the assigned checkout's environment and inspect its Makefile before building):

- `examples/dreamcast/basic/cache-safety`
- `examples/dreamcast/basic/mmu`
- `examples/dreamcast/basic/mmu/resident-vm` — translated data and carrier/fiber probe.
- `examples/dreamcast/basic/mmu/resident-fault` — prepared guard/zero-commit and full-state retry probe.
- `examples/dreamcast/basic/mmu/resident-pin` — retained mappings, exact physical byte runs and caller-owned token lifetime.
- `examples/dreamcast/basic/mmu/resident-file` — explicit read-only residency from ISO9660 /cd through direct GD-ROM, with pin/eviction/cancellation checks.
- `examples/dreamcast/basic/mmu/resident-exec` — executable VM primitives with original direct-disc A/B/A members, translated returns across fiber yields and caller-owned quiescence.
- `examples/dreamcast/basic/sq-safety`

These are entry points, not a request to run all tests or a claim of success.
Build only in an assigned isolated checkout. Record the exact compiler/flags,
revision and result. Separate host, target-link, emulator and hardware evidence.

## Known gate and task handoff

Host models and emulator results do not prove cache/DMA visibility or RAM-mod behavior.

Before editing, state the bounded bug/feature, file scope, owning checkout,
related decision IDs in `notes.md`, and interface partners. On completion or
interruption, update the assigned private handoff with evidence, remaining dirty
work and one next action. Propose central decision/changelog updates to
integration; do not silently rewrite another subsystem's contract.

# Overlay build tools

For the [single-slot example](../../examples/dreamcast/drop-in/overlay/),
build libOVL and run this in the example directory with the KOS environment loaded:

```sh
gmake -C "$KOS_BASE/addons/libOVL"
python3 -B "$KOS_BASE/utils/kos-overlay/embedded.py" --resident main.c --output game.elf bonus.c
```

`embedded.py` expects the standard resident linker script and one freestanding
C file per member with an `int overlay_entry(void *)` entry. The filename stem
names the member. The resident includes generated `dco_project.h` and `images.h`.
The tool probes resident size, relinks at an aligned address and verifies the
reserved slot before writing the ELF. Override the 8192-byte slot with
`--slot-bytes`. Use `project.py` for separate packages or multiple slots.

## Inspect a member

Build-time components of the fork's overlay work; **not a runtime loader**.
It describes one already-linked ELF32 little-endian SH executable member within
an explicitly budgeted execution slot. No third-party Python modules are needed.

```sh
python3 elf_plan.py member.elf --slot-base 0x8c100000 --slot-size 0x2000 > member.json
python3 -m unittest -v test_plan.py
python3 check_target.py --tool-prefix sh-elf-
```

Link each member for its intended execution address. A translated-address build
uses that virtual address instead; changing the plan cannot relocate the code.
Separate text/read-only and writable load segments at page boundaries. The
default planning granularity is 4096 bytes, configurable with `--page-size`;
this does not assert that the target supports an arbitrary page size.

The deterministic, path-free JSON records image SHA-256/length, execution slot,
entry offset, ELF flags, and each PT_LOAD's file range, memory range, exact zero
tail, page coverage and ELF permissions. Gaps between segments remain gaps.
Offsets named `memory_offset`, `zero_offset` and `page_offset` are slot-relative;
`file_offset` is relative to the original ELF file. Zero tails are never rounded
up to an inferred alignment. Retain the original ELF unchanged with its plan.

Execution addresses, file offsets and physical backing are deliberately separate.
ELF p_paddr/linker LMA is not used as a runtime physical address or DMA target.
The same description can inform a direct-mapped or future MMU-backed loader.
Page spans can overlap when adjacent segments have identical ELF permissions;
they are coverage metadata, not independent allocation requests. Differing
permissions within one page are rejected rather than silently merged.

The tool rejects malformed load ranges, slot overflow, overlapping segments,
unbacked/unaligned entry points and unsupported loading actions (including
dynamic linking, interpreters and TLS). It does not inspect instructions, resolve
imports/relocations, process section tables, register unwind tables or invoke
constructors. It is a **layout check**, not complete executable/ABI certification
or a security boundary. ELF flags are descriptive: they do not promise SH-4 NX,
isolation, DMA suitability, physical contiguity or a valid hardware address.

The JSON is host-build metadata, not a frozen target ABI or new archive
format. A loader still needs image admission, resident memory, cache/TLB
publication, execution/callback retirement and failed-load behavior. These are
not implemented here. Existing KOS ELF libraries and arch_exec are unchanged.

`check_target.py` requires a GNU SH compiler/binutils prefix (optionally an
absolute prefix). It compiles the small original fixture, links it at P1 and P0
addresses, and checks the plan against linker symbols. These are compile/link
checks only; the fixture linker script is not a complete application script.

Layout semantics follow the [System V ELF program-header specification](https://refspecs.linuxfoundation.org/elf/gabi4+/ch5.pheader.html).

## DCo@ packaging

`dco_pack.py` adds stricter build-time admission and a deterministic package for
the P1 runtime profile and an explicit translated-VM profile. It leaves the
layout-only planner unchanged. Runtime loading is implemented separately in
the optional `libOVL` addon.

```sh
python3 dco_pack.py pack member.elf member.dco member.json \
    --slot-base 0x8c100000 --slot-size 0x2000
python3 dco_pack.py verify member.dco member.json
python3 dco_pack.py pack translated.elf translated.dco translated.json \
    --profile vm --slot-base 0x101ff000 --slot-size 0x2000
python3 -B -m unittest -v test_plan.py test_package.py
```

Outputs must be fresh paths; input and existing outputs are never overwritten.
The packer checks the written package against the ELF before writing its
manifest. Keep the JSON and its hashes on the PC. For standalone members,
supply a distinct `--member-id` per member in a slot (default 0). Initialize
`ovl_expected_t` with `package_bytes` and `member_id` from that manifest.
Projects assign these numbers automatically. Build and stage the catalog and
members together. The console cannot detect same-ID, same-size substitutions.

### Fixed-linked C and freestanding C++

Use unstripped ELF32 little-endian GNU SH4 ET_EXEC, ELF flags exactly 9,
System V ABI/version 0, a fixed execution address, and readable non-WX load segments.
Profile 1 (`--profile p1`, the default) uses a P1 address.
Slots are 32-byte aligned in base and size, nonempty and at most 1 MiB. The
host checks the possible P1 RAM window only; it does **not** prove installed RAM,
reservation or absence of aliases. The target must check its actual memory limit
and the application's linker reservation, heap, resident objects and stacks.

Profile 2 (`--profile vm`) instead requires base and size aligned to 4096 bytes,
a nonempty slot of at most 1 MiB wholly within `[0x1000, 0x7c000000)`, and one
permission intent per covered 4 KiB page. Execution addresses need not be
contiguous physical RAM; `p_paddr` still conveys no backing allocation policy.
The intended consumer uses the separate `vm_exec` owner/writer API and keeps
the caller-owned application context selected across all live uses. The fixed-P1
creation path explicitly refuses profile 2 before old-image retirement. The VM
consumer is implemented and its combined emulator/lifetime tests pass; see the
addon README for evidence and the remaining hardware validation limits.

Profile selection is explicit, never inferred from a package's address. Unknown
profiles and expected-manifest/profile mismatches are rejected. The P1 coverage unit remains 32 bytes.

Allowed allocated sections are `.text`, `.rodata`, `.data`, `.bss` and their
dot-suffixed subsections with matching type/flags and PT_LOAD byte mapping.
Metadata is restricted to `.symtab`, `.strtab`, `.shstrtab`, `.comment` and
nonallocated `.debug*` PROGBITS. Require one full symbol table and a defined
global function `_overlay_entry` at the ELF entry. Reject undefined/weak/common/
TLS symbols, undeclared absolute imports, remaining relocations, dynamic linking
and unwind sections. Absolute references are limited to `SLOT_BASE` and explicitly
declared resident imports.

The optional `.ovl_init` and `.ovl_fini` sections contain aligned SH-4 function
addresses in initialized writable data. Use the linked tables in [fixture.ld](fixture.ld)
and the [example build flags](../../examples/dreamcast/basic/overlay/build.py).
SH GCC emits `.ctors` and `.dtors`. Disable exceptions, RTTI, thread-safe
local statics and C++ atexit registration. Use C linkage for the entry and
public bindings. Hooks must have signature `void(void)`. The packer checks
each target against defined function addresses, then checks the serialized
entry, tables and targets against initialized segment spans. The loader
snapshots both tables and checks the live addresses against the slot.

The source-level entry contract is `int overlay_entry(void *context)`, with
resident services supplied through the application-defined context. A symbol
table proves neither that C signature nor the safety of arbitrary pointers or
instructions. Use the original fixture/build recipe and matching application ABI;
do not present the check as arbitrary executable certification. The compile
fixture uses `-ml -m4-single -Wa,--isa=sh4`, freestanding/non-PIC code and disabled
unwind tables. Explicit assembler ISA selection prevents a default SH4A target
tag from silently entering this profile; no global KOS compiler flag is changed.

### Byte layout

All integers are little-endian. The payload layout is identified by two ASCII bytes.

| Offset | Header field |
| --- | --- |
| 0 | bytes `44 43 6f 40` (`DCo@`) |
| 4 | ASCII `EL` (ELF) or `PK` (compact), u16 header length 64 |
| 8 | u32 member ID |
| 12 | u32 segment count, 1–16 |
| 16 | u32 execution base |
| 20 | u32 slot bytes |
| 24 | u32 entry offset relative to slot |
| 28 | u32 ABI profile: 1 = fixed P1, 2 = translated resident VM |
| 32 | u32 payload offset, `64 + 32 * count` |
| 36 | u32 payload length |
| 40 | u32 total package length, at most INT32_MAX |
| 44 | u32 descriptor length 32 |
| 48 | Four u32 values for init offset, init count, fini offset and fini count. |

Offsets are slot-relative byte offsets. Counts measure pointers. An absent table
uses two zeros.

Each descriptor is six u32 values: memory offset, initialized file bytes,
memory bytes, payload offset, ELF permissions and alignment, followed by
eight zero bytes. The exact zero tail starts at memory offset + file bytes.
For ELF payloads the descriptors are followed immediately by the **entire unchanged original
ELF**, with no padding or trailer. Non-loadable ELF metadata remains included
in package identity; a load-segment-only hash is insufficient.

The manifest distinguishes whole-package SHA-256 from original-ELF SHA-256.
Host verification checks the expected identity, re-admits the matching ELF and
reconstructs the package to reject descriptor/header disagreement. Determinism
means the same input bytes, slot and member ID produce the same output; the packer does
not normalize paths/debug metadata already present in the input ELF. Review
input debug/file-symbol information before distributing it.

The optional [runtime](../../addons/libOVL) reads the package once from disc or memory, copies admitted file extents and
initializes exact BSS tails. Its `check_runtime.py` tests compile the actual C
with host OS/I/O shims under ASan/UBSan; they do not execute SH-4 code. Runtime
execution is checked separately by the P1 and explicit-VM examples; hardware
acceptance remains open. No direct-DMA or MMU execution claim follows from
package verification alone. `check_target.py` verifies real
GCC-built P1 and translated packages with explicit profiles, rejects translated
input under the default P1 profile and rejects existing output overwrite. These
are target compile/link and host packaging checks, not translated execution.

### Compact deployment and object groups

Pass `--compact` to `dco_pack.py pack` or `project.py package`.
The payload contains just initialized segment bytes in descriptor order.
Each source starts exactly where the last one ended. Source alignment is
one after packing. Original ELF alignment, slot placement, permissions,
zero tails and startup rules still undergo normal admission. Retain the
unstripped ELF and manifest together for verification and GDB.

```sh
python3 dco_pack.py verify member.dco member.json --elf member.elf
python3 project.py link overlays.json linked --group a a.o --group b b.o objects.o
python3 project.py package linked/overlays.json deploy --compact
```

Supply one group per configured member, using distinct plain ELF filenames.
The linker uses the project placement scripts. This is an alternative to
supplying already linked ELFs. Run the same final resident link check below.

## Resource banks

Run `python3 bank.py level.json output` with a fresh output directory.
Compile the generated `level.h` into the resident game and put `level.bin`
on the ISO. Use a lowercase identifier for the filename stem. Inputs are
relative to the JSON file. For example, a material can depend on a texture.

```json
[
  {"id":7, "kind":"texture", "layout":1, "file":"floor.rgb565"},
  {"id":10, "kind":"data", "file":"materials.bin", "requires":[7]}
]
```

IDs are nonzero uint32 values. A texture's layout ID selects a game-owned
libPVR prototype. Declare indexed palettes as `palette` dependencies. Use
`package` for a complete DCo@ image. Add `lz4_bytes` for a raw LZ4 block,
giving its exact decoded length. For compressed banks, initialize the pinned
`addons/libLZ4/upstream` submodule. The host builds its block decoder once
per invocation with `HOST_CC` (default `cc`) and checks the decoded length.
The packer validates embedded package layouts after decompression. Keep the
original ELF and trusted package manifest for full symbol and identity checks.
The packer orders dependencies first and checks zero padding to a 2,048-byte
boundary. The linker merges weak markers for byte-identical texture inputs.
The registry compares their addresses alongside asset ID and layout without
reading back textures. The marker must remain resident until the last user
releases the texture. Use NULL for private hand-written entries.

The host compares the written bank and catalog with the generated bytes.
Run `python3 bank.py --verify level.json output` to repeat the comparison
against the original inputs before deployment. See the
[loader contract](../../addons/libOVL/README.md#resource-banks).

## Explicit game projects

`project.py` coordinates multiple fixed-linked members without choosing when the
game loads them. Each slot holds one active member. Distinct slots can coexist.

Create a project manifest next to the game's build inputs:

```json
{
  "slots": [
    {"name": "game", "profile": "p1", "base": "0x8c100000", "bytes": 32768}
  ],
  "members": [
    {"name": "menu", "slot": "game", "elf": "build/menu.elf"},
    {"name": "play", "slot": "game", "elf": "build/play.elf"}
  ]
}
```

Addresses are examples, not a reservation in an existing game. Names are unique
lowercase identifiers (up to 48 characters; `count` is reserved). Unknown fields,
duplicate JSON keys, overlapping distinct slots and unused slots are errors.
Members sharing the SAME named slot are intentional. ELF paths are relative to
the manifest directory with no absolute paths or `..`; this is a trusted build
tool, not a filesystem sandbox. Numeric fields accept integers or hex strings.

1. `python3 project.py layout overlays.json build/layout`

   Generates `member_menu.ld`, `member_play.ld`, and `slots.ld`. Include the
   member's fragment before its normal member section script to define
   `SLOT_BASE` and any declared resident imports. Continue using the documented
   restricted compilation profile and link-time section layout.

   Include `slots.ld` **inside the resident linker's SECTIONS**, after ordinary
   resident sections and before defining its heap-start symbol (normally `_end`).
   It emits dedicated `.dco_<slot>` NOLOAD sections at the selected P1 addresses.
   Do not also reserve a C array for those same slots. Fixed placement can create
   a gap below the heap: choose addresses deliberately and review the final map.

   An explicit `vm` slot emits no physical reservation. Its member still links
   at the selected VMA; backing belongs to `ovl_slot_create_vm` at runtime.

2. Compile/link the members, then run:

   `python3 project.py package overlays.json build/packages`

   Outputs `member_<name>.dco` plus each existing verification manifest,
   `dco_project.h/.c`, and `project.json`. Compile the generated C into the
   resident game. The catalog provides named slot/member IDs, slot options,
   explicit profile numbers, package filenames and lengths.
   Run `python3 project.py verify overlays.json build/packages` to compare the
   staged files with a fresh build from the original ELFs. Supply `--compact`
   for compact output. This command also checks the resident catalog sources.
   Use the corresponding explicit P1 or VM constructor; copy slot options if
   adding application observers. Prefix filenames with your chosen `/cd`
   directory when loading. Retain existing token/ownership rules.

   The report includes initialized bytes, BSS, occupied extent and tail headroom
   per member. Tail headroom is not total allocator capacity or whole-system
   memory use. Internal segment gaps remain part of the occupied extent.
   IDs are sorted by name and can change when the project changes: recompile
   consumers, do not persist the numbers in save files or external protocols.

3. Check the **final resident ELF after linking the generated catalog**:

   ```sh
   python3 project.py check-resident overlays.json build/game.elf \
       --ram-end 0x8d000000 --stack-bytes 65536
   ```

   Select the RAM/stack budgets for the target; they are not detected by this
   host command. It checks exact dedicated writable NOBITS P1 reservations,
   allocated-section overlap and heap/stack bounds. `--heap-symbol` overrides
   `_end`. The initial checker supports resident allocated sections entirely
   within canonical P1 RAM, not resident P0/P2 aliases, OCRAM or custom regions.
   It intentionally refuses layouts outside that proof rather than certifying
   them. A VM slot's backing/context/alias ownership is NOT checked here.

Layout and package commands require fresh output directories and never overwrite
old builds. All semantic validation precedes output creation; an I/O error can
still leave a partial directory. Publish only after successful packaging AND
final-link checking. Wire the manifest, member ELFs and generated catalog into
the game's build dependencies; do not mix outputs from different project builds.
Generation is byte-deterministic for the same inputs. Project reports/catalogs
do not add host paths; the unchanged original ELF may still contain debug paths.

The final-link report binds the resident ELF hash, not arbitrary raw pointers,
installed RAM, actual stack high-water or malicious section/symbol metadata.
Existing target admission and application lifetime requirements still apply.

Validation: `python3 -B -m unittest test_project.py test_package.py test_plan.py`;
`python3 -B check_project_target.py --tool-prefix sh-elf-` checks actual SH-4
links and generated catalog compilation, including invalid final-link bounds.
These are host and compile/link checks, not new emulator or hardware evidence.

### Group size and symbols

After linking members, optionally run `python3 project.py fit overlays.json fitted.json`
beside the inputs. Each configured size is a hard ceiling. The result retains
the bases and rounds the largest linked extent including gaps and BSS up to
32 bytes for P1 or 4096 bytes for VM. Use the fitted file for the final layout,
package and resident check. Refit whenever members change.

An optional project-level `"imports": {"_overlay_events": "0x8c0fffe0"}` maps
ELF names to fixed resident addresses. The generated member scripts provide
those bindings. The final resident check requires every import to resolve at
the declared address as a defined global object or function with a valid extent.
Reserve its position in the resident script and share matching declarations.
An optional member-level `"exports": ["_read_value", "_member_value"]` generates
`dco_project_symbol(&view, DCO_MEMBER_B, "_read_value")` in the catalog header.
Lookup checks the slot and member number. Keep the acquisition live through
the last use of the returned pointer and supply its exact type.

### Debugging a shared slot

Open the resident ELF in a Python-enabled SH-4 GDB from the SDK root. Register
each matching ELF and trusted manifest before running the target.

```gdb
source utils/kos-overlay/ovl_gdb.py
ovl-register build/a.elf build/packages/member_a.json
ovl-register build/b.elf build/packages/member_b.json
set breakpoint pending on
break read_value
```

The script breaks at the first instruction of `ovl_debug_event`. It uses the
SH-4 argument registers to match the slot and member number, adds the member symbols
before initialization and removes them after finalization. Use named source
breakpoints so GDB can resolve them again on reload. Keep the registered
ELFs unchanged. Unregistered members run without member symbols.

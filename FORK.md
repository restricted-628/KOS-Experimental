# What this fork changes

This is Joseph Black's experimental integrated fork of
[KallistiOS](https://github.com/KallistiOS/KallistiOS), published as
`restricted-628/KOS-Experimental`. It builds on the work of KOS and its contributors;
it is not the official KOS release or a drop-in compatibility promise.

For the reviewed master revision and links by task, see [BRANCH.md](BRANCH.md).
The [branch guide](BRANCHES.md) preserves the older contribution-topic map.

## Upstream foundation versus fork additions

Upstream KOS already supplies threads, VFS, networking, hardware drivers, PVR
submission, math, DMA, cache/store queues and MMU mechanisms. Those are not
new inventions of this fork. The additions and changed policies below extend
that foundation; some are candidates for upstream review and others belong
in addons.

| Area | What this integrated fork adds or changes | Current boundary |
| --- | --- | --- |
| Fibers and services | Cooperative continuations within a KOS thread, synchronization, optional XMTRX preservation and integrated Fiber Service Executor support | Fibers share their carrier thread's TLS, errno and address space; they are not isolated processes |
| Disc access | Direct SPI/Holly paths are the default for /cd and the migrated generic disc APIs; explicit BIOS APIs remain | Both ISO9660 backends select high density for recognized GD-ROMs. Track CDDA stays low-density. BIOS streams need explicit migration. |
| DMA and GAPS | G1/G2 ownership, request retirement, SRAM owner/lease/transfer lifetimes and BBA/resident-loader protection | Not a complete dynamic BBA/dcload driver-switching system or hardware DMA proof |
| Memory and time | Checked cache/SQ/MMU lifetimes, caller-backed heaps, exclusive TMU1 use, workqueue/filesystem lifetime fixes and clock argument corrections | Each mechanism has caller-ownership requirements; no blanket constant-time or memory-protection claim |
| Startup policy | Dreamcast INIT_DEFAULT_ARCH includes INIT_MMU | This is a fork default, not part of the narrow MMU contribution; applications using explicit flags must choose deliberately |
| 2D/3D graphics | Chunk asset/model/scene pipeline, animation, skinning/morphing, lighting, toon/wire paths, particles, cells and tilemaps, with host asset tools | [libPVR](addons/libPVR/README.md) owns the high-level graphics library. The driver remains in libkallisti. |
| Graphics math | Direct SH4ZAM integration, including affine 3x4 hierarchy/skeleton work and fast-power specular lighting | Not a global removal of legacy KOS math or a measured hardware speed/precision guarantee |
| File-backed VM | Optional immutable direct-disc read faults with per-carrier admission and reclaim of idle pages from the same file | No writeback, process isolation or paging on arbitrary stacks |
| Tile passes | Per-pass region entries, sort policy, mixed direct/buffered registration and ticketed async list flush | An async transfer borrows the source; its ticket does not retire the rendered scene |
| Media and compression | Optional LZ4 adapters; ADX codec and checked playback; mono AHX and MPEG-1 Layer II decoding; AFS/ACX readers and host tools; managed SFD with optional synchronized ADX | Component-specific format limits apply. Playback coverage does not establish physical device retirement |
| Devices and low-level APIs | Additional PVR, Maple, VMU, sound, storage and lifecycle work | Several areas still need focused extraction and hardware validation |

Inherited upstream changes, including the merged NAOMI 2 support, remain credited
to upstream. Their presence does not mean this fork has been validated on a
physical NAOMI 2.

## Choose the right checkout

Use `master` for the integrated SDK. The [branch map](BRANCHES.md) describes earlier review topics. Build one complete fiber provider and use matching headers and libraries. After updating the checkout, refresh all submodules and [rebuild](doc/manual/system.md).

## Read before migrating

- [Direct-default APIs and explicit BIOS migration](doc/manual/disc.md#disc-backend-selection)
- [Direct DMA examples and remaining adapters](doc/manual/disc.md#transfer-examples-by-destination)
- [GAPS/BBA/resident-loader ownership](doc/manual/transfer.md#gaps-bridge-ownership)
- [Direct graphics math](doc/manual/geometry.md#direct-sh4zam-graphics-math)
- [Affine skeleton integration](doc/manual/geometry.md#affine-skeletons)
- [LZ4 memory and stepping contracts](addons/liblz4/README.md)

## Validation and contribution status

This remains work in progress. Host tests establish software properties, target
builds establish compilation/linking, and emulator runs establish behavior in
that emulator configuration. None alone proves physical-console timing,
appearance, electrical DMA behavior, 32 MiB RAM-mod compatibility or performance.

For a specific subsystem, use the [manual](doc/README.md) and its linked
examples. Earlier [verification records](doc/history/verification.md) apply to
the builds and configurations they describe. The [changelog](CHANGELOG.fork.md)
tracks integration into this fork independently of upstream acceptance.

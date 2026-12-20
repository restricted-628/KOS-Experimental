# libPVR

Use `<libpvr.h>` for the high-level graphics API or include individual
headers such as `<dc/pvr_chunk_model.h>` and `<dc/pvr_geometry.h>`.
The Dreamcast `<kos.h>` umbrella includes both the driver and libPVR.

## Driver and addon boundary

The comparison uses KallistiOS `4ed1b9e4` and KOS Experimental `f37e5146`.
The fork had 82 tracked files under `hardware/pvr`, including all 19 upstream
paths. Of those upstream paths, 13 had fork changes. The split keeps all
upstream driver paths and moves the fork's higher-level implementations
out of the kernel.

| Owner | Responsibilities |
| --- | --- |
| [PVR driver](../../kernel/arch/dreamcast/hardware/pvr) | TA registration, lists, primitive headers, multipass and scanout layout, raster callbacks, render tickets, IRQ, DMA, store queues, VRAM, surface layout, transfers and readback |
| [libPVR](src) | Camera and transform helpers, animation, collision, projection, clipping, material recipes, lighting, deformation, Chunk, texture archives, fixed-slot residency, sprites, cells, tilemaps and particles |
| Platform | The existing video, VBlank, ELAN, matrix and math entry points remain in their upstream locations |
| Other addons | SH4DER effects, SH4ZAM math, libVQ encoding, LZ4 decoding and media players retain their own build and ownership rules |

The VRAM heap remains in the driver because readback pins and releases
allocations. The fixed-slot cache in libPVR chooses which assets to retain.
Geometry and Chunk query `pvr_list_current()` immediately before submission.
The caller still owns the scene, list, storage and completion checks.

## Building and migration

After updating the checkout, re-source the Dreamcast environment and rebuild
the kernel and addons together. The GCC and Clang link groups include
`-lPVR`. A custom static link should group `-lkallisti -lPVR -lsh4zam`
with its usual runtime libraries. The kernel export tables still advertise
the existing loadable-module symbols. Standard static linking can discard
unused graphics code.

Host tools that compile sources directly should use `addons/libPVR/src`
and add `addons/include` alongside the architecture headers. Public headers
live in [addons/include/dc](../include/dc). Run
`python3 utils/check-pvr-math.py` after building to check archive ownership,
private state access and direct math imports.

[Chunk](../../doc/manual/chunk.md#chunk-model-streams) is the model family. Existing
`pvr_chunk_*` APIs and stored asset formats are unchanged. The SH4DER
[Chunk example](../../examples/dreamcast/pvr/sh4der_chunk) and
[effects tests](../../utils/sh4der-chunk-effects-test) use the new name.
Compact VQ codebooks and compact skinning palettes still describe distinct
storage layouts.

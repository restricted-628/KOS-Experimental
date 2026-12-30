# libPVR

Use `<libpvr.h>` for the high-level graphics API or include individual
headers such as `<dc/pvr_chunk_model.h>` and `<dc/pvr_geometry.h>`.
The Dreamcast `<kos.h>` umbrella includes both the driver and libPVR.

## Combining effects and overlays

The [graphics example](../../examples/dreamcast/drop-in/graphics/) builds one
ELF. Its libOVL member copies the palette into resident memory and unloads.
The HACC pass uses libPVR's PVRX adapter. The resident samples the result
and draws a SH4DER quad animated by SH4ZAM. A display ticket protects the
texture. No CPU readback is needed.

Build and verify packaged data on the host. Keep prepared caches and their
storage immutable. Ordinary wire, toon and outline draws on SH-4 check the
layout and bound strips as they draw. They skip the full record walk.
For changing geometry, rebuild the cache before drawing again. Use the
explicit cache validation functions for diagnostics.

## First model

The [rotating gem](../../examples/dreamcast/drop-in/chunk-model/) starts
with an OBJ. Open the converted model once with `pvr_chunk_model_open`.
Initialize a static `pvr_chunk_drawer_t` with `pvr_chunk_drawer_init` and
your target dimensions. Inside the opaque callback, call
`pvr_chunk_draw_model(&drawer, &model, &world)`. Pass NULL for identity.

The camera faces the origin from (0, 0, 4), +Y up, with a 60° vertical
field of view. Normals get a white key light and 25% ambient fill.
Without normals, the drawer keeps the model colors. To customize:

- Replace the camera with `pvr_chunk_drawer_camera` or set `drawer.lighting`.
- Assign admitted textures to `drawer.textures`. Draw in each required list;
  only matching strips emit. Keep textures live through render completion.
- Use `pvr_chunk_draw_prepared` for a reused vertex plan or
  `pvr_chunk_draw_object` for a static hierarchy. Supply a larger aligned
  workspace for strips longer than 64 vertices.

See the [drawer API](../include/dc/pvr_chunk_draw.h) and the
[scene example](../../examples/dreamcast/pvr/chunk_scene/) for animated assets.

## HACC and PVRX

Use the [HACC build flags](../libhacc/README.md) for HACC translation units.
With SH4DER initialized, libPVR also supplies the PVRX functions declared in
`<sh4der/sh4der_pvrx.h>`. Define `SH4DER_PVRX_HAVE_RTT` before including
that header directly to expose the sized RTT begin. The compatibility code
uses one scene producer and KOS-owned event handlers and transfers.

## Movable bank textures

For a direct single-pass game, include `<dc/pvr_bank_frames.h>` and link
`-lPVR -lOVL`. See the [complete disc example](../../examples/dreamcast/pvr/overlay_banks/bank-frames.c).
Call `pvr_bank_frames_open` with layouts, a VRAM budget, a live texture count
and per-bank loading options. Budget for the current and incoming generation
together. Setup allocates three sets of scene storage. Submitting a frame
does not allocate another set. The loop initializes PVR with defaults and
ARGB8888 palettes unless you set `borrow_driver`.

Schedule the first bank with `pvr_bank_frames_load`. Pass an update callback
to `pvr_bank_frames_run`, or call `pvr_bank_frames_tick` from your own loop.
The callback selects the current recipe and draw functions. It can request
a replacement while the old bank stays visible. An occupied loading slot
returns `EBUSY`. Retry on a later update. The owner polls transfers, activates
ready banks between frames and releases the old generation after its last
ticket completes. Enable `compact` to try one relocation per tick after a
generation drains. Fixed and held textures stay put.

Stop by returning zero from update. Call `pvr_bank_frames_close` even on
errors. Yield and retry on `EAGAIN`. A stopped draw submits a valid prefix,
reports `ECANCELED` and retires normally. If the driver loses a ticket after
drawing, the loop retains its allocations and reports `EIO` on close.
Keep the driver and resources alive in that case.

For manual scene control include `<dc/pvr_bank.h>`. Give
`pvr_bank_target` a dedicated heap, zeroed records and immutable
layout prototypes. Identical IDs, layout and content can share a published
record across generations. Keep the registry alive through final retirement.
Linear input for single-level twiddled layouts uses `linear_source`. Native
encoded VQ goes to the physical storage address. The driver computes its
sampling address separately. Indexed layouts require a declared ARGB8888
palette dependency and exclusive ownership of the corresponding entries.

Set `layout.fixed = true` for a stable VRAM allocation. Releasing the last
bank reference still frees it. Every overlapping scene needs its own token,
scene, bindings and pins. A shared texture stays physically pinned until
every scene retires or discards its own hold. Overlapping palette entries
must refer to the same resident colors and range. The managed loop waits
on a palette conflict before retrying the bind.

Begin a scene with sorted texture IDs and a live bank token. Bind its table
to Chunk materials for that scene. After a successful tracked finish, pass
the exact ticket to `pvr_bank_scene_track` and retire at COMPLETE. Discard
only unsubmitted bindings. An uncertain submission must retain the pins.
Use `pvr_bank_compact_step` between scenes and rebuild each subsequent
table and header. See [overlay_banks](../../examples/dreamcast/pvr/overlay_banks).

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
`python3 tests/check-pvr-math.py` after building to check archive ownership,
private state access and direct math imports.

[Chunk](../../doc/manual/chunk.md#chunk-model-streams) is the model family. Existing
`pvr_chunk_*` APIs and stored asset formats are unchanged. The SH4DER
[Chunk example](../../examples/dreamcast/pvr/sh4der_chunk) and
[effects tests](../../tests/sh4der-chunk-effects-test) use the new name.
Compact VQ codebooks and compact skinning palettes still describe distinct
storage layouts.

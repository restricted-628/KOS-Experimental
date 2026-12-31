# libPVR

Use `<libpvr.h>` for the high-level graphics API or include individual
headers such as `<dc/pvr_chunk_model.h>` and `<dc/pvr_geometry.h>`.
The Dreamcast `<kos.h>` umbrella includes both the driver and libPVR.

## Share an image across windows and models

Include [dc/pvr_image.h](../include/dc/pvr_image.h) for allocation-free,
textured four-corner strips. SFD, SAN, TM2X and KVX use the same vertex
builder. Each corner has screen X/Y, reciprocal depth, source X/Y in pixels,
ARGB modulation and additive color. The strip order is TL, TR, BL, BR.
Use ordinary sprite cells for atlas animation with fixed rectangles.

For example, draw two windows from the same 320×240 image in a buffered
opaque list. The caller reserves stride 320, retains the allocation through
the frame ticket and supplies its sampling address as `texture`.

```c
pvr_image_view_t image = {texture, PVR_TXRFMT_YUV422 |
    PVR_TXRFMT_NONTWIDDLED | PVR_TXRFMT_X32_STRIDE, 512, 256};
pvr_image_batch_t batch;
pvr_image_point_t points[8];
pvr_image_rect(points, 0, 0, 320, 240, 1, 0.5f, 0.5f, 319, 239, 0xffffffff, 0);
pvr_image_rect(points+4, 320, 0, 320, 240, 1, 80.5f, 60.5f, 159, 119, 0xffffffff, 0);
points[7].x -= 36;
points[4].argb = 0xff8080ff;
size_t drawn = 0;
int error = pvr_image_prepare(&batch, &image, NULL, PVR_IMAGE_OPAQUE,
                              PVR_FILTER_BILINEAR, 1);
if(!error)
    error = pvr_image_draw(&batch, points, 2, &drawn);
```

The half-texel inset keeps bilinear filtering inside the image. Use
`pvr_image_build` for direct or multipass recording. Record the complete
`batch.packets[0..batch.color]` in the same list and pass. A buffered
submission error can leave a drawn prefix. Retain its resources until
the tracked scene completes. Never move or overwrite a live bank texture.

For a separate opacity plane, use a presorted translucent list, a reserved
ARGB8888 bank initialized by `pvr_image_mask_palette`, a PAL8 mask view with
that bank encoded in its format, and premultiplied color. Mask and color
use the same source pixels with independent polygon extents. The pair
attenuates the destination and adds color in order. A masked quad costs
320 bytes of list storage. Ordinary opaque, translucent and additive draws
reuse one header across consecutive quads in a batch.

### Compact images on Chunk materials

The texture resolver declares power-of-two polygon sizes for strided
surfaces without changing storage. For example, 320×240 uses 512×256
and fills U through 0.625 and V through 0.9375. With normalized content
UVs prepare `pvr_chunk_image_uv_t uv = pvr_chunk_image_uv(&binding)`
once and chain `pvr_chunk_image_prepare_vertex` with `&uv` after UV animation.
For cached or custom geometry multiply U and V by `uv.u` and `uv.v` once.
Skip the transform for models already authored in polygon coordinates.
Reserve the shared stride, keep UVs in the visible area, and use separate
immutable binding tables for in-flight surface slots. A texture binding
does not acquire a frame hold.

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

For direct rendering, include `<dc/pvr_bank_frames.h>` and link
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
returns `EBUSY`. Retry on a later update. The game thread publishes completed
reads, runs staged conversions and activates ready banks between frames.
It releases the old generation after its last ticket completes.

The default read-ahead thread uses a 16 KiB stack. It reads into reserved
storage through the existing direct drive queue. Contiguous native texture
runs can share a transfer of up to 64 sectors. An individual larger asset
keeps its own transfer. Staged assets yield to the owner before scratch is
reused. Call `pvr_bank_frames_pump` between ticks to publish batches sooner.
With `manual_io = true` the owner also submits and reaps reads. Pump often
in that mode to avoid pacing I/O by the display.

Enable `compact` to move at most one texture on a maintenance tick after
a generation drains. A pin blocking a lower fit defers the scan until a
physical pin drops. When an allocation fails from fragmentation the load
can wait for submitted scenes, compact synchronously and retry once.
Budget for that pause at transitions. Fixed textures never move, no live
hold is forcibly dropped, and a real capacity shortfall still returns
`ENOSPC`.

### Direct tile-major multipass

Set `config.multipass` to a `pvr_bank_multipass_t` with the driver's init
parameters, pass array and count. Depth policies and tile routes are
optional. A borrowed direct driver needs only its matching count. Supply
`frame->draw_pass` and one `frame->masks[p]` per pass. List the sorted
union of texture IDs used across all passes once. The driver opens each
list and calls the draw function with the pass index and list type. All
passes share one table and one tracked scene. Leave single-pass callbacks
unset. Buffered vertex DMA and explicit render targets use the lower-level
scene API.

Stop by returning zero from update. Call `pvr_bank_frames_close` even on
errors. Yield and retry on `EAGAIN`. A stopped draw submits a valid prefix,
reports `ECANCELED` and retires normally. If the driver loses a ticket after
drawing, the loop retains its allocations and reports `EIO` on close.
Keep the driver and resources alive in that case.

### Add game services

Include [pvr_game.h](../include/dc/pvr_game.h) and put the frame configuration
in `pvr_game_config_t.frames`. [runtime.c](../../examples/dreamcast/pvr/overlay_banks/runtime.c)
shows setup, a direct disc task, simulation, render preparation and shutdown.
Call `pvr_game_open`, `pvr_game_load` and `pvr_game_run` or `pvr_game_tick`.
During a pause or loading screen, `pvr_game_pump` progresses the disc task,
retires tickets and pumps bank I/O without drawing or switching generations.

Each enabled game role has a joinable KOS thread, a persistent child fiber
and a bounded mailbox. Set its `handle`, `data`, `depth`, `stack_bytes` and
optional `priority`. Zero depth selects four messages. Zero stack size
selects the [role preset](../../doc/manual/projects.md#choose-where-game-work-runs).
Each thread adds an 8 KiB dispatch stack. Disabled roles allocate nothing.
Post two copied words with `pvr_game_post`. Retry required messages on
`EAGAIN`. Use `game_worker_stopping(self)` to end long operations promptly.
The worker can yield with `fiber_switch(fiber_main())` at a safe point.

Render preparation has its own thread and a 16 KiB task fiber by default.
The owner takes a snapshot. The preparation worker writes the next CPU
result. Budget one input and two outputs, individually rounded to
32 bytes. The owner can reuse the last completed result for that generation.
Expect a NULL result until ready and after a switch. Keep driver calls,
texture binding, palette changes and TA submission on the owner. A prepared
buffer is valid through draw only. Copy any data needed after that.

The optional `register_jobs` callback is exclusively for add-ons. With it,
the loop creates the single shared executor, calls the callback to register
one or more services and starts it. Without it, the game leaves the executor
available to another owner. An application that already has a running executor
must leave this callback NULL. The demo uses it for raw LZ4 compression and
decompression of the cue. Bank decoding through `loading.decode` remains
synchronous on the owner.

Stop external producers and complete application work that must run before
calling `pvr_game_close`. Unread mailbox entries may be abandoned during
shutdown. The loop signals all workers, drains the optional disc task,
joins game workers, destroys only its own add-on executor,
releases any pending snapshot and closes the frame loop. Retry on `EAGAIN`
until the handle clears. Keep the caller's disc, catalogs, callback data
and external service storage alive through close.

### Manual binding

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

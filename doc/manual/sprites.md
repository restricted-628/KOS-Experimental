# Sprites, tilemaps and particles

[Manual](../README.md) · [Previous · Textures and VRAM](textures.md) · [Next · Transforms, lighting and animation](geometry.md)

Use [cells](../../addons/include/dc/pvr_cell.h) for reusable animated pieces, [tilemaps](../../addons/include/dc/pvr_tilemap.h) for a scrolling grid and [particles](../../addons/include/dc/pvr_particle.h) for independent short-lived elements. These interfaces emit geometry into storage you supply. The application controls time, ordering and [scene submission](video.md).

## Budget a frame

Measure the visible tilemap with `pvr_tilemap_measure()` before `pvr_tilemap_compile()`. For a 320 by 240 viewport of 16-pixel tiles, an aligned view covers 20 by 15 cells. A fractional scroll can expose 21 by 16, or 336 cells. This bounds visible grid positions for that example. Clipping and the selected output representation determine actual vertex capacity.

Sample cell states using one application clock, resolve materials, then compile packets into the appropriate lists. Preserve translucent ordering when batching. When particles disappear at high counts, check the fixed pool and output capacity separately. A larger pool cannot fix a full vertex buffer.

Run [sprite cells](../../examples/dreamcast/pvr/sprite_cells) before introducing a [serialized cell asset](../../examples/dreamcast/pvr/cell_asset). Compare [scrolling](../../examples/dreamcast/pvr/tilemap) with [particles](../../examples/dreamcast/pvr/particles) to isolate a bad view rectangle from an exhausted pool.

## Detailed reference

- [Cell-sprite animation and composition](#cell-sprite-animation-and-composition)
- [Cell-sprite assets](#cell-sprite-assets)
- [Bounded scrolling tile maps](#bounded-scrolling-tile-maps)
- [Caller-owned PVR particles](#caller-owned-pvr-particles)

## Cell-sprite animation and composition

`dc/pvr_cell.h` adds a caller-owned layer above the established sprite atlas
and packet compiler. It supplies the missing relationship between reusable
cells, independently timed step streams, whole-sprite motion, signed priority,
material routing, and per-corner color without creating a retained scene or
animation manager.

The ownership path is explicit:

```text
application clock and stream views
        -> sampled caller-owned cell states
        -> resolved caller-owned cells
        -> compact hardware sprites or colored quad strips
        -> existing material/list submission
```

No function allocates, starts a worker, retains an input pointer after return,
or performs work unless called. Applications that use only the original sprite
geometry pay no runtime or storage cost for cell streams.

### Cell state and streams

A `pvr_cell_state_t` selects one atlas cell and carries its local offset,
rotation, scale, signed priority, visibility/flip flags, application material
identifier, and four diffuse plus four offset colors. The material identifier
is routing metadata; this layer deliberately does not own textures or submit
parameter headers.

A key replaces only fields named by its mask. Stream keys are ordered by
nondecreasing timestamp, allowing multiple slots to change together. Each
stream has its own offset, maximum time, and one-shot or repeat policy. A
repeating stream maps into `[0, time_max)`; a nonrepeating stream clamps into
`[0, time_max]`.

`pvr_cell_stream_list_sample()` first copies the sprite's complete base state
and then applies streams in list order. Later streams override only the fields
they name, so separate eye, mouth, equipment, and body streams can operate on
the same cell sprite without duplicating unrelated state. Output is published
only after every stream succeeds. A second caller-owned cell array is the
failure-atomic workspace.

Playback clocks and timestamp event meaning remain in the generic animation or
application layer. This keeps independently repeatable cell streams usable
without introducing a mandatory global clock.

`pvr_cell_stream_collect_events()` traverses an admitted generic event track
on one stream's own offset/repeat time base. It counts full repeated cycles
arithmetically and publishes only up to caller capacity in chronological order,
so a delayed frame cannot create unbounded work.

### Composition and priority

`pvr_cell_sprite_resolve()` composes every sampled local cell under one
position, rotation, and scale. It retains the source slot, signed priority,
material identifier, and globally modulated per-corner colors beside an
embedded `pvr_sprite_instance_t`. Because that instance is the first member,
the resolved array is directly consumable as a strided sprite-instance stream.

Priority does not silently modify reciprocal PVR depth. Applications may keep
author order or call `pvr_cell_resolved_sort()` for deterministic ascending
priority and slot order before list/material routing.

`pvr_cell_sprite_apply_transform()` binds the generic animation transform to
the whole sprite without creating another motion representation. Translation
and XY scale compose directly. A quaternion must represent planar Z rotation;
three-dimensional rotation fails with `ENOTSUP` instead of being flattened.

### Two geometry paths

Uniform-color cells should use `pvr_cell_sprite_compile_2d()` or
`pvr_cell_sprite_compile_3d()`. They retain the compact 64-byte hardware sprite
packet and established inferred fourth-corner behavior.

Cells that need independent A/B/C/D diffuse or offset colors use the colored
variants. Those emit one four-vertex textured strip per visible cell, costing
128 bytes of vertex data but preserving every corner color. The choice is
explicit and per batch, so basic sprites do not pay for the richer format.

Both paths compact hidden cells while preserving the order of visible input.
Material identifiers stay in the resolved array, allowing the application to
partition or submit batches through existing checked PVR material APIs.

### SH4ZAM integration

Whole-sprite and per-cell rotations use SH4ZAM's paired sine/cosine for
angles up to 64 radians in magnitude. Larger finite angles use libm so
accumulated turns do not saturate the target's phase conversion.
Three-dimensional hardware sprites and colored quads then use the shared
SH4ZAM-backed batch projection path.

The public state and stream contracts do not expose SH4ZAM types. This keeps
assets and application data portable while ensuring the target hot paths use
the optimized implementation. Tiny mask application, color packing, and
priority comparisons remain scalar because converting those operations into
vector math would add overhead without useful parallel work.

### Authoring and material-routing closure

The core stream/list, transform, priority, material metadata, color, and 2D/3D
geometry paths are complete. `pvr-cell-convert` provides host-side declarative
authoring for atlas regions, base cell tables, independent stream lists, and
every partial key field. It emits checked CELL state plus normalized atlas
geometry rather than introducing a target-side content parser.

`examples/dreamcast/pvr/cell_asset` exercises that production path end to end.
It materializes one authored asset, samples and priority-sorts one resolved
sprite, then filters its material identifiers into opaque, punch-through, and
translucent passes. The example also exercises per-corner colored quads; their
rectangle-order A/B/C/D attributes are reordered to the A/B/D/C topology
required by a complete triangle strip.

Texture conversion and general scene-editor import remain separate host-tool
concerns. They do not require another cell runtime or changes to the CELL
contract.

## Cell-sprite assets

`CELL` is the pointer-free storage form for the cell-sprite runtime. It stores
complete base cells and any number of independently timed key streams. Atlas
geometry, texture residency, whole-sprite placement, clocks, events, and PVR
submission remain application-owned.

The format does not create a second animation system:

1. `pvr_cell_asset_open()` validates the complete immutable byte image.
2. `pvr_cell_asset_materialize()` decodes into caller-owned base-cell, key, and
   stream-view arrays.
3. The resulting `pvr_cell_asset_runtime_t` feeds
   `pvr_cell_stream_list_sample()` and the established resolve/compile path.

No operation allocates memory, spawns a thread, retains an output pointer, or
performs PVR work.

### Wire layout

Every integer and floating-point word is little-endian. The 64-byte header is
followed by three contiguous fixed-record arrays:

| Array | Record bytes | Contents |
| --- | ---: | --- |
| Base cells | 72 | atlas index, local transform, priority, flags, material, four diffuse colors, four offset colors |
| Streams | 20 | first key, key count, time offset, time maximum, repeat policy |
| Keys | 88 | timestamp, slot, field mask, and one canonical partial cell state |

The header records every count and byte span, a payload CRC-32, and a separate
header CRC-32. Stream key spans must be gapless and cover the key array exactly.
Keys must be ordered within each stream and obey that stream's repeat/clamp
interval. Fields not selected by a key mask are encoded as zero; this makes one
authored asset byte-stable and lets admission reject hidden data or accidental
uninitialized storage.

### Authoring and loading

The host-only `pvr-cell-convert` utility consumes a strict declarative manifest
and an atlas image. It checks pixel regions against the inspected image,
normalizes their UV coordinates, writes CELL through the same public encoder,
reopens that result through the target validator, and emits a C
`pvr_sprite_atlas_t`. The image itself and its path are not stored. See
`utils/pvr-cell-convert/README.md` for the complete grammar.

Specialized host tools can instead construct ordinary `pvr_cell_state_t` and
`pvr_cell_stream_t` arrays, call `pvr_cell_asset_measure()`, allocate exactly
that many bytes, and call `pvr_cell_asset_encode()`. The same encoder is
available on target, but unused code remains removable by section garbage
collection.

After opening an asset, allocate arrays using `view.cell_count`,
`view.key_count`, and `view.stream_count`. Materialization checks all capacity,
alignment, overlap, and source-lifetime rules before publishing the runtime
descriptor. The byte image may be released after materialization because the
runtime views borrow the decoded arrays rather than serialized storage.

Atlas-cell indices and material identifiers are deliberately opaque. They are
resolved by the same application atlas and pass-routing policy used for cells
authored directly in C.

`examples/dreamcast/pvr/cell_asset` is the complete build and runtime example:
it creates an atlas fixture, compiles a declarative manifest, embeds CELL,
materializes it into fixed caller-owned arrays, samples three streams, and
routes the resolved cells across three PVR polygon lists.

## Bounded scrolling tile maps

`dc/pvr_tilemap.h` compiles a visible region of a caller-owned map into
ordinary colored PVR vertices and draw descriptors. It builds on the existing
cell compiler, homogeneous clipper, material system, and geometry sinks.
It is not a retained scene graph, editor file format, or automatic renderer.

### Storage and addressing

- A row-strided `uint32_t` index array selects reusable tile definitions.
  `PVR_TILEMAP_EMPTY` leaves a hole. Row padding is never interpreted as tiles.
- Definitions select atlas UV rectangles, flips, four corner colors, offset
  colors, and application material/list/priority metadata. The grid supplies
  dimensions; atlas-cell dimensions and pivots do not move tile edges.
- Each axis independently clips to the finite map, wraps (including negative
  coordinates), or repeats the nearest edge tile outside the map.
- The view applies scroll, positive nonuniform scale, rotation in radians,
  and a screen anchor, then clips to a rectangular viewport. Layers/parallax
  are separate calls with different scroll, anchor, depth, or material policy.

The transform is `anchor + rotation(scale * (map_position - scroll))`.
Depth is a positive PVR reciprocal-W value, not a cell-priority conversion.
UV flips preserve the geometric winding and the authored color-corner order.

### Bounded work and memory

`max_candidates` limits the inverse-viewport tile window before reading any
indices. Its count includes a one-tile rounding margin and may include tiles
later rejected by exact clipping. A rotated viewport's bounding window can
be larger than its final visible footprint. An over-budget window returns
`E2BIG`; range overflow returns `ERANGE` instead of wrapping coordinates.

`pvr_tilemap_measure()` returns exact candidate, visible-tile, and vertex
counts for a stable map/view. `pvr_tilemap_compile()` performs its own complete
preflight, then writes only when both caller-owned buffers are sufficient.
Thus callers with reusable capacity can skip the separate measurement call.
Sources must remain unchanged for the entire compile call, including across
thread scheduling. Failure leaves geometry, descriptors, and result unchanged.
Source/output aliasing is rejected.

Interior tiles need four vertices. Edge tiles are clipped as two triangles
with interpolated UV/base/offset colors; their output is independent triangle
triplets. One descriptor identifies each visible tile's vertex span. Measure
for exact capacity rather than assuming four vertices for every tile.

There is no heap allocation, thread, cache, global state, or cost at KOS
startup. Fixed stack scratch holds at most two clipped triangle fans. Only
candidate references are admitted, so malformed data elsewhere in a large
map is not an error until that data enters the candidate window. This is a
runtime selection API, not a whole-file integrity validator.

### Existing rendering integration

Descriptors start in logical row-major order and retain pre-wrap coordinates.
An application can sort them without moving vertex storage. It selects the
material, opens the appropriate PVR polygon list, and submits each span with
the existing canonical geometry sink. Opaque, punch-through, and translucent
lists are admitted; modifier lists are not tile surface lists. Numeric
priority is not automatically translated into depth or cross-list ordering.

The cell compiler supplies established A/B/D/C strip ordering, UVs and corner
colors. Fully visible tiles avoid clipping. Edge tiles reuse the frustum
clipper with an identity screen transform, then restore the caller's depth.
Degenerate tangent triangles are excluded from submission and capacity counts.
View rotation uses SH4ZAM for angles up to 64 radians in magnitude and
libm range reduction for larger finite angles.
Inverse selection and large-coordinate cancellation use double arithmetic;
no performance gain over hand-specialized tile loops is claimed.

The [procedural example](../../examples/dreamcast/pvr/tilemap) demonstrates
addressing, nonsquare tiles, padded stride, colors, flips, and list routing.
Existing texture residency and upload APIs remain responsible for texture
ownership and transfer completion. This compiler performs neither operation.

## Caller-owned PVR particles

The particle layer is an allocation-free bridge between application-owned
state and existing PVR geometry. It is not a retained renderer and does not
create a thread, fiber, timer, callback, random-number generator, texture,
material, scene, or list.

### Pool ownership

`pvr_particle_stream_t` describes a bounded strided array. The prefix of each
record is `pvr_particle_t`; application data may follow it. Pool clearing and
all mutations touch only that prefix.

Inactive records need only have a valid `flags` field. Call
`pvr_particle_pool_clear()` before first use when the pool does not already
contain initialized records. Spawning copies its seed before inspecting the
pool, validates every slot flag, and publishes into the first inactive slot
only after complete validation. A seed may therefore alias a pool record.

No free-list allocation is hidden inside the API. Applications needing a
different replacement policy can write their own inactive slot and continue
using the same stepping and geometry functions.

### Deterministic stepping

The application supplies elapsed seconds explicitly. Active particles use
constant-acceleration integration:

```text
position += velocity * dt + 0.5 * acceleration * dt * dt
velocity += acceleration * dt
```

Scale and rotation advance linearly. A step crossing a lifetime boundary is
clamped to that exact boundary before the active flag is cleared. A scale
reaching zero also expires the record. Every active transition is computed in
a dry run before the first mutation, so invalid state or floating-point
overflow cannot expose a partially advanced pool.

This deterministic contract lets a game, fixed-step loop, replay system, or
fiber choose scheduling policy without the particle layer silently reading a
global clock.

### Geometry paths

Three output paths share the same state:

- `pvr_particle_emit_sprite_instances()` compacts active visible particles
  into `pvr_sprite_instance_t`. The result goes directly to the checked 2D or
  3D sprite-cell compiler. Cell selection, scale, rotation, and UV flips are
  retained. The sprite material owns uniform color because the hardware
  sprite vertex packet has no per-corner colors.
- `pvr_particle_compile_billboards()` expands each visible particle into two
  independent canonical triangles. It supplies full-range UVs and the
  particle's packed color, so either colored or textured ordinary polygon
  materials may be used.
- `pvr_particle_compile_trail()` connects adjacent active visible records with
  independent camera-facing quad segments. Inactive, hidden, coincident, or
  edge-on records break continuity. Endpoint widths use `scale_x`, and endpoint
  colors are preserved for Gouraud interpolation.

Billboard and trail output is projected through the established checked
geometry path and uses the same memory/current-list/buffered-list sinks as
other canonical vertices. Material and list submission remain explicit.

### Failure and resource behavior

All counts, strides, address ranges, flags, finite values, capacities, and
input/output overlap are checked. Geometry construction performs a dry run
before publication. If final projection ever rejects a vertex, the returned
`produced_vertices` identifies the complete projected prefix.

The implementation has no initialization hook and consumes no permanent RAM.
An application pays only for the records and output buffers it declares, and
link-time section garbage collection removes unused entry points.

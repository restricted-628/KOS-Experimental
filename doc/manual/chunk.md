# Chunk models

[Manual](../README.md) · [Previous · Transforms, lighting and animation](geometry.md)

A Chunk model separates the geometry stream from material bindings, animation and draw policy. The word *compact* still describes specific storage choices such as a skinning palette or VQ codebook.

Start with the [lit model](../../examples/dreamcast/drop-in/chunk-model/)
and [drawer defaults](../../addons/libPVR/README.md#first-model) for a static
model or hierarchy. The drawer uses the active list and caller-owned scratch.
It does not open a scene, read files or allocate textures.

## Packaging contract

Rebuild the converter, libPVR and its consumers together. Regenerate `.chk`
files from source. The converter reopens the assembled asset and checks the
decoded geometry, section contents and relationships before writing it.
Only the host verifies authored bytes. Target-local cell, UV, layer and
cache encoders leave checksum fields zero. Use host tools for deployable files.

The SH-4 build expects immutable converter output. It reads model and
volume counts directly and binds the scene without scanning animation keys,
joint bindings, skin weights, morph deltas or cooked packets to validate them.
Keep the bytes and any borrowed workspace alive. I/O, decode results, alignment,
capacity and live resource ownership still depend on the running game.
[Finite values](geometry.md#floating-point-inputs) are a precondition on
Dreamcast. Checks for nonfinite values described below apply on the PC.

## Bring up a model

1. Prepare the asset with the [converter](../../utils/pvr-model-convert) and inspect it using the [inspector](../../utils/pvr-model-inspect). Verify counts, required sections and supported attributes before investigating a draw failure.
2. Open the [model](../../addons/include/dc/pvr_chunk_model.h), resolve [resources](../../addons/include/dc/pvr_chunk_binding.h) and prepare any [cache](../../addons/include/dc/pvr_chunk_cache.h). Keep borrowed stream bytes immutable. A decoded image and the GPU-ready surface have separate lifetimes.
3. Establish a static pose and one material using [Chunk asset](../../examples/dreamcast/pvr/chunk_asset). Add [textures and materials](../../examples/dreamcast/pvr/chunk_resources), [skin](../../examples/dreamcast/pvr/chunk_skin) and [lighting](../../examples/dreamcast/pvr/chunk_spotlight) one at a time.
4. Classify the model, open the target list and choose an [emitter](../../addons/include/dc/pvr_chunk_render.h). Use `pvr_chunk_model_emit()` for immediate work or `pvr_chunk_model_emit_prepared()` for prepared inputs. Use the clipped family for geometry crossing the clip boundary.
5. Finish the scene in the application. Release textures and replaceable draw storage according to their [transfer](transfer.md) and [render](video.md) consumers.

## Diagnose a missing draw

| Observation | Inspect first |
| --- | --- |
| Static mesh draws, skinned mesh does not | Joint indexes, bind pose, palette count and prepared record layout |
| Mesh disappears at a screen edge | Frustum classification, clipping path and scratch capacity |
| Only one material vanishes | Texture ID, material role, active list and opacity policy |
| Second instance changes the first | Shared mutable pose, workspace or an overwritten in-flight binding |

Use [scene composition](../../examples/dreamcast/pvr/chunk_scene), [joint seams](../../examples/dreamcast/pvr/chunk_joint_seam) and [two-volume assets](../../examples/dreamcast/pvr/chunk_volume_asset) for focused comparisons.

**Common lookups**

[Typed stream views](#typed-stream-views) · [Prepared vertex plans](#prepared-vertex-plans) · [Explicit skinning](#explicit-skinning) · [Explicit shape motion](#explicit-shape-motion) · [Chunk files and optional compression](#chunk-files-and-optional-compression) · [Draw caches](#draw-caches) · [Texture tables](#texture-tables) · [Material resolution](#material-resolution) · [Independent runtime coordinates](#independent-runtime-coordinates) · [Preflight and failure](#preflight-and-failure) · [Concurrency and lifetime](#concurrency-and-lifetime)

## Detailed reference

- [Chunk model streams](#chunk-model-streams)
- [Chunk model texture and material binding](#chunk-model-texture-and-material-binding)
- [Independent Chunk UV source sections](#independent-chunk-uv-source-sections)
- [Material layers](#material-layers)
- [Chunk model rendering](#chunk-model-rendering)

## Chunk model streams

KOS Chunk models separate vertex data from polygon state. Vertex records use
32-bit words; polygon records use 16-bit words. Both streams are explicitly
bounded and end with a terminal record, so consumers never have to discover a
length by reading past caller-owned memory.

`pvr_chunk_model_validate()` is the admission boundary. It checks the complete
model without allocating memory:

- record classes, lengths, and exact terminal placement;
- the word stride and entry count of every vertex and shape format;
- finite position, normal, center, and radius values;
- unique vertex-index ranges, reserved packed-normal bits, and encoded UV
  ranges;
- material payload lengths;
- strip, triangle, quad, and modifier-volume framing;
- overflow-safe aggregate counts; and
- every polygon index against the ranges actually defined by vertex records.

Validation intentionally does not mutate or retain the streams. Applications
can keep compact data in read-only storage, map it from an asset container, or
construct it in caller-owned memory. `pvr_chunk_iterator_next()` provides a
safe allocation-free view of each complete record for inspection and tooling.

`pvr_chunk_model_open()` combines that admission check with an immutable model
view and cached summary. The source words remain caller-owned and must not be
modified while the view is in use.

### Typed stream views

After validation, callers do not need to reproduce the stream's internal size
arithmetic:

- `pvr_chunk_vertex_batch_decode()` exposes the first index, entry count,
  format, and exact per-entry word stride of a vertex record;
- `pvr_chunk_vertex_batch_get()` returns one bounded entry with a decoded
  finite XYZ or XYZW position and the original raw attribute words;
- `pvr_chunk_strip_iterator_init()` and `pvr_chunk_strip_iterator_next()` walk
  the separately framed strips inside one polygon record; and
- `pvr_chunk_strip_vertex_get()` resolves one indexed reference, its format
  words, and the optional per-triangle user words that follow the vertex which
  completes that triangle.

`pvr_chunk_vertex_attributes_get()` expands recognized vertex normals, packed
colors, intensities, user data, and generic metadata into a format-neutral
value. The generic metadata field is deliberately not treated as a complete
skinning influence; applications that use it for model-specific deformation
must supply an explicit interpretation. The corresponding strip decoder
retains legacy unsigned-normalized UV records and decodes the preferred signed
8.8 and 6.10 fixed-point records. Signed records provide approximately
`[-128, 128)` at `1 / 256` precision or `[-32, 32)` at `1 / 1024` precision,
including negative and repeated coordinates. The decoder also expands signed
normals and ARGB color and retains bounded per-triangle user words.

`pvr_chunk_model_vertex_attributes_get()` resolves an index directly from an
admitted model without allocating memory. Admission rejects overlapping
vertex ranges, so the answer is deterministic. The lookup scans bounded
records and remains the zero-preparation path.

### Prepared vertex plans

Frequently rendered models can replace repeated record scans with an optional
caller-owned `pvr_chunk_model_plan_t`. `pvr_chunk_model_plan_query()` reports
the exact index storage before any caller buffer is modified, and
`pvr_chunk_model_plan_build()` indexes the vertex pages of the admitted model.
Skin and shape preparation reuse that immutable plan.

The direct index divides the 16-bit vertex namespace into 256 pages of 256
indices. Only pages containing defined vertices consume caller storage. Lookup
therefore remains constant-time without imposing a flat 65,536-entry table on
a sparse model. Each page entry records the bounded source-word offset and
vertex format needed to decode that one index. Missing pages and holes report
`ENOENT`; malformed or modified plan metadata reports `EILSEQ`.

The plan allocates nothing and retains no hidden state. It borrows its compact
entry array and copies the admitted model view. The source streams, index
entries, and plan must remain immutable and at their original addresses while
the plan is used. Applications that draw a model rarely can continue using the
immediate view and pay no index-storage cost.

Both decoded forms retain access to the raw bounded views, allowing uncommon
application policy without weakening the checked framing boundary.

### Explicit skinning

`pvr_chunk_skin_bind()` associates one compact influence record with every
vertex in a prepared model. Records are strictly ordered by vertex index and
carry four 16-bit joint indices plus four unsigned-normalized weights. Active
weights must sum to exactly 65535, inactive slots are canonical zeroes, every
joint must fit the declared palette, and every admitted model vertex must be
covered exactly once. This replaces draw-order-dependent accumulation with a
deterministic, byte-comparable side table.

Binding completely validates the model-to-influence relationship before it
writes the caller-owned sparse-page lookup. `pvr_chunk_skin_source_build()`
then decodes positions, normals, and floating influences once into an exact
32-byte-aligned caller workspace. The resulting source feeds
`pvr_chunk_skin_apply()` for each sampled joint palette without reparsing the
Chunk vertex stream. The operation uses the existing bounded deformation
kernel and its SH4ZAM target path.

A completed `pvr_chunk_skin_pose_t` retains the binding and dense deformed
array. `pvr_chunk_skin_pose_vertex_get()` maps the original 16-bit model index
to its pose vertex in constant time, so render policy callbacks can replace
position and consume the deformed normal without creating a global vertex
buffer. Applications that do not bind a skin link no additional state and
allocate no lookup, source, or pose storage.

Skin4 remains the compact and optimized common path, but it is no longer a
representation ceiling. `pvr_chunk_skin_general_t` stores one ordered span per
model vertex plus a packed unsigned-normalized joint/weight array. Spans may
contain any count representable by their 16-bit length, must pack without
gaps, and must each sum exactly to 65535. The general binding and source stages
retain the same complete validation, sparse-page lookup, caller-owned storage,
and pose-resolution contracts as Skin4, then feed
`pvr_skin_apply_spans()`. A host compiler can therefore reduce a skin to four
weights when the error budget permits it and preserve every influence when it
does not, without introducing draw-order-dependent accumulation.

`pvr_deform_bounds_calculate()` closes the culling contract after either
morphing or skinning. It scans any strided canonical deformation stream once,
publishes its exact current-pose AABB, and derives a conservative sphere around
that box. The sphere can be passed directly to
`pvr_frustum_classify_sphere()` before rendering; it may be looser than a
minimum enclosing sphere, but cannot reject visible deformed geometry. The
operation allocates nothing, ignores normals, and leaves output unchanged on
empty, malformed, overflowing, or nonfinite input.

CHNK can carry that same representation in a pointer-free little-endian `SKIN`
section. On the host, `pvr_chunk_skin_general_section_open()` verifies framing,
checksums, reserved fields, ordered gapless spans, joint bounds, nonzero
weights, and exact normalized totals before publishing a borrowed view. The
indexed accessors decode individual records, while
`pvr_chunk_skin_general_section_materialize()` fills caller-owned aligned span
and weight arrays only after capacities and overlaps are completely checked.
The resulting `pvr_chunk_skin_general_t` goes through the existing model-aware
query and bind path; the section parser does not duplicate or weaken that
authority. Applications that do not load a skin section allocate nothing.

An optional pointer-free `SKEL` skeleton section completes the authored skin
contract without embedding target pointers. Each fixed record binds one skin
joint ordinal to one unique hierarchy-node ordinal and carries its finite
column-major inverse-bind matrix. The host validates both CRCs, exact sizes,
reserved bytes, node bounds, duplicate bindings, and every matrix component
before publishing a borrowed view. Materialization fills caller-owned joint
records only after all capacities, alignments, and overlaps are preflighted.

`pvr_chunk_skeleton_palette_build()` composes each completed hierarchy world
matrix with its inverse bind and derives the matching inverse-transpose normal
matrix. It proves every input and every nonsingular result in a first pass,
then publishes both caller-owned arrays in a second pass. This directly feeds
the existing Skin4 or general-N deformation kernels; no skeleton object,
temporary palette, worker, or allocator is hidden inside the PVR runtime.

### Explicit shape motion

`pvr_chunk_shape_bind()` associates one or more sparse morph targets with a
prepared model. Each target is a strictly ordered set of canonical position
and normal deltas keyed by the original 16-bit model vertex index. Binding
uses the immutable caller-owned plan, rejects duplicate or
absent indices and non-finite deltas, and proves every target-to-base
relationship before modifying the caller's sparse-page lookup.

`pvr_chunk_shape_source_build()` decodes the base vertices once in ascending
index order and expands each sparse target into a target-major dense array in
one exact, 32-byte-aligned caller workspace. Missing records become zero
deltas. `pvr_chunk_shape_motion_bind()` then pairs each dense target with an
optional scalar animation track and fallback weight. Its output feeds
`anim_morph_targets_sample()`, followed by `pvr_chunk_shape_apply()` and the
existing bounded morph kernel. The complete per-frame path is:

```
sample scalar channels -> apply dense morph targets -> resolve pose -> emit
```

`pvr_chunk_shape_apply()` checks that sampled targets retain their original
dense pointer and ordering before publishing output. A completed
`pvr_chunk_shape_pose_t` resolves original model indices in constant time for
the immediate or cached deformation callback. The shape layer allocates
nothing, owns no playback clock, and is completely absent from applications
that do not bind shape data.

CHNK stores the same sparse representation in a pointer-free little-endian
`MRPH` section. Each target names one gapless span in a packed delta array;
each delta stores a 16-bit model vertex index and finite XYZ position/normal
changes, with canonical zero W components reconstructed by the loader.
On the host, `pvr_chunk_shape_section_open()` checks framing, checksums, ordered target
spans, finite records, and strictly increasing indices before publishing a
borrowed view. Indexed accessors decode individual spans and deltas, while
`pvr_chunk_shape_section_materialize()` fills caller-owned target and delta
arrays only after complete capacity, alignment, and overlap validation. The
result still passes through `pvr_chunk_shape_bind()`, which remains the sole
authority for proving every sparse index exists in the selected model.

Scene-instance morph weights are stored separately in pointer-free
little-endian `WGHT`. Ordered bindings name a hierarchy node and its model,
then own one finite STEP, LINEAR, or explicit cubic Hermite scalar channel per
target. Host validation checks
gapless channel and key spans, strict key times, CRCs, and the exact aggregate
interval. `pvr_chunk_morph_animation_section_validate_scene()` proves each
node/model association against `HIER` and `MODL`, then proves the referenced
`MRPH` target count matches the binding. Materialization fills caller-owned
`anim_scalar_hermite_key_t`, `anim_track_view_t`, and
`pvr_chunk_shape_channel_t` arrays, so the existing shape-motion sampler and
deformation kernel remain the only runtime path.

### Chunk files and optional compression

`pvr_chunk_asset_open()` admits a bounded `.chk` file whose vertex
and polygon streams are separate 32-byte-aligned sections. Each section has an
independent stored size, decoded size, codec, dictionary identifier, and CRC32.
The fixed header has its own CRC and reserved-zero fields, and every span is
checked for overflow, overlap, and natural word alignment before it is exposed.

Raw sections are borrowed directly when the container address permits it. A
compressed or unaligned section is materialized into exact caller-owned
workspace. The loader reads statistics for the exact vertex and polygon
pair from a directly readable `MODL` table. For a pair assembled by the game
without a matching record, it calls `pvr_chunk_model_open()` on those streams.
The core container API allocates nothing and creates no worker or codec dependency.

CHNK uses a fixed
64-byte header and a checksummed directory of 32-byte descriptors. At least
one vertex and one polygon stream are required. Equal type-local ordinals form
the implicit pairs used by `pvr_chunk_asset_model_workspace_query()`
and `pvr_chunk_asset_model_load()`. The explicit pair operations can instead
join any admitted vertex and polygon ordinals, allowing canonical draw-order
segments to share one immutable vertex stream. The original workspace and
load calls remain ordinal-zero wrappers. The container's sphere is
conservative for every model, so multi-model loading is correct even before a
pipeline supplies narrower per-model metadata.

Host-produced CHNK files additionally carry one pointer-free `MODL` model
table. Its fixed 112-byte record maps each model ordinal to required vertex and
polygon streams, an exact finite local sphere, and zero-based ordinals for
that model's optional resource, volume, compact skin, general skin, skeleton,
morph, and cooked-cache sections. The table selects the two required streams
independently and admits shared streams. `UINT32_MAX` denotes an absent optional
section. Bytes 56 through 111 hold the fourteen fields of
`pvr_chunk_model_info_t` in declaration order, each as a little-endian
unsigned 32-bit word. The converter checks field widths, CRCs, reserved
fields, bounds and typed references. It recomputes the summary from the
decoded pair and compares every field before publishing the file.

`pvr_chunk_model_table_workspace_query()` and
`pvr_chunk_model_table_load()` remain allocation-free and replace the
container-wide conservative sphere with the selected model's exact bounds.

Resource tables, volume data, compact or general skins, skeleton bindings,
morph targets, hierarchies, animations, cooked caches, and application-defined
sections are optional; repeatable types are addressed by zero-based ordinal
rather than by adding pointers to the fixed asset view. Unknown nonzero section
identifiers remain queryable for forward compatibility.

Volume data uses a pointer-free little-endian `VOLM` section containing exact
compact triangle, quad, or strip volume records. The descriptor table only
names gapless record spans; it does not flatten topology into a second
collision format. The header stores the total triangle count at byte 36.
The host checks this count against the decoded records along with the section
CRC and record boundaries.
`pvr_chunk_volume_section_record_get()` returns an ordinary
`pvr_chunk_record_t`, and the flattened section iterator delegates each record
to the existing `pvr_chunk_volume_iterator_t`. Consequently collision queries,
modifier preparation, winding rules, record boundaries, and zero-to-three
triangle user words retain one implementation. A standalone section can be
checked against an admitted model with
`pvr_chunk_volume_section_validate_model()`, which rejects every unresolved
vertex index before the application uses the data.

Directory descriptors are ordered by increasing stored-data offset. Host validation
proves the complete directory checksum, each section span and codec, decoded
alignment, raw-size identity, and nonoverlap before publishing either core
stream. `pvr_chunk_asset_section_get()` and
`pvr_chunk_asset_section_find()` return checked borrowed views. The matching
workspace query and load APIs preserve zero-copy access for aligned raw bytes
and decode compressed sections into caller-owned workspace.

Use `--emit-asset` with a `.chk` output path. The converter always emits the
section directory and `MODL` table. It reopens the result and validates its
sections and their relationships before publishing the file. Host tools
check content CRCs. Dreamcast builds reuse immutable views and skip those
checksums. Keep the original bytes alive while any view borrows them.

When CHNK input polygon data contains Chunk volume records, the converter
also writes a `VOLM` volume-data section automatically. The host serializer
copies the admitted records exactly, and the converter reloads the resulting
section and binds every expanded triangle back to the model before publishing
the file. Models without volume records gain no section and pay no file or
runtime-memory cost.

### Embedded PVM textures

Package one complete [PVM](textures.md#pvm-texture-archives) in the model.
For example, these commands keep the geometry compressed and leave the
texture data ready for direct disc reads.

```sh
python3 utils/pvrtex/pvm.py --direct wall.pvm 7=wall.dt
utils/pvr-model-convert/pvr-model-convert --emit-asset --lz4-vertices \
    --texture-id 7 --pvm wall.pvm wall.obj wall.chk
```

The converter embeds the PVM unchanged in a raw, sector-aligned
`PVR_CHUNK_ASSET_SECTION_PVM`. It checks every model resource and every
auxiliary layer against the archive before publishing. Use the same
identifiers as the OBJ mappings or glTF texture ordinals. A single PVM
serves every model in a scene. Plain and compact PVMs use staged reads.

Use `pvr_txr_archive_open_chunk()` from `<dc/pvr_texture_archive.h>` with
a reader relative to the start of the `.chk` and its exact length. Query
the workspace size with NULL and zero, then open with that storage.
Only directory and texture metadata are read. Lookup, palette, staging and
[direct VRAM transfers](textures.md#direct-pvm-reads-from-disc-to-vram)
work as for a standalone PVM. Pass zero as the direct read base for a
standalone `.chk`, or the aligned AFS member offset for an uncompressed
`.chk` member. Both direct calls add the PVM offset internally. For custom
positioned reads add `archive.source_offset` to the PVM-relative range.
Retain the reader and directory through the last use. The model continues
to refer to IDs in the application's texture table.

### glTF texture images

Without `--pvm`, base-color images referenced by imported glTF/GLB materials are
compiled into one pointer-free `TEXS` texture-image section. The host tool
decodes external, buffer-view, or base64 image sources, requires exact
power-of-two dimensions from 8 through 1024, selects RGB565 for opaque images,
ARGB1555 for binary alpha, or ARGB4444 for graduated alpha, and writes
pre-twiddled 16-bit storage bytes. Each stable texture ordinal has independent
metadata and a payload CRC; the section also checksums its entry table, full
data span, and header. Images not referenced as base color are not retained,
and an explicit `--texture-id` continues to mean application-owned texture
content, so neither case adds a section.

`pvr_chunk_texture_section_open()` admits the complete section without
allocation. Indexed and identifier lookups return borrowed immutable image
views. `pvr_chunk_texture_image_surface_init()` derives an unbound checked
surface, after which the application may allocate or bind VRAM and use
`pvr_chunk_texture_image_upload()` with the normal CPU, store-queue, or DMA
transfer policy. This closes image compilation and binding without making the
model container own VRAM, residency, transfer workers, or frame lifetime. VQ,
mip generation, palette assignment, resizing, and non-base-color material
roles remain explicit host-pipeline extensions rather than silent conversion.

Authored glTF material opacity is retained as renderable compact state.
`OPAQUE` materials use one/zero blending, `MASK` materials retain alpha and
route to the punch-through list, and `BLEND` materials use source-alpha/
inverse-source-alpha blending and route to the translucent list. `doubleSided`
sets the compact double-sided strip policy. Because the hardware exposes one
global punch-through threshold rather than a per-material threshold, imported
`MASK` materials currently require the glTF default cutoff of 0.5; applications
should set `pvr_set_punch_through_alpha(128)` for that pass. MTL `d` and `Tr`
values are likewise preserved, with partial opacity using the translucent
route. Unsupported alpha contracts fail conversion rather than silently
changing authored semantics.

The importer lowers authored triangle, triangle-strip, and triangle-fan
primitives to the same canonical triangle stream. Alternating strip winding is
resolved before strip construction. By default, `pvr-model-convert` searches
each opaque batch for shared edges and can rotate and reorder faces to reduce
strip count and polygon words. Masked and blended faces retain source order.
Use `--join-strips` to limit joining to adjacent faces in authored order or
`--no-join-strips` for one strip per face. Rebuild external strip indices and
auxiliary attributes when changing the conversion policy.

A base-color texture may select any present texture-coordinate set, and its finite
offset, rotation, and nonuniform scale are baked on the host before signed
UV8/UV10 or floating-point selection. Neither feature adds a target topology,
texture-transform object, scene dependency, or per-frame calculation.

With `--scene-root`, the host-side canonical scene IR writes one `HIER`
hierarchy section containing an identity root bound to model ordinal zero.
The converter then loads, admits, and binds that section through the target
implementation before publishing the CHNK file. The OBJ boundary has only one
model and therefore emits only this explicit root; the glTF/GLB importer
populates the same IR for an authored selected scene rather than defining
another target format.
Every unique mesh/skin pair in that selected scene becomes a separate CHNK
model ordinal; repeated instances of the same pair share the ordinal, while
hierarchy nodes retain their distinct local transforms. Static
`EXT_mesh_gpu_instancing` transforms are lowered into ordinary child draw nodes
under the authored node's transform, leaving no extension machinery in the
target runtime. Each model receives exact `MODL` bounds and its own optional
resource-manifest, cooked-cache, general-skin, skeleton, and morph ordinals.
Identical vertex and polygon payloads are serialized once and referenced by
independent MODL ordinals, so differently skinned specializations do
not duplicate immutable geometry. Joints outside the selected scene and their
required ancestors become transform-only pose anchors without pulling detached
draws into the scene. Multi-model raw and LZ4-framed outputs are reloaded with
persistent nonoverlapping decode workspace before publication. Each optional
section is independently serialized, assigned, materialized, and checked for
its owning model; a missing section on one model does not shift another
model's type-local ordinal.
With `--rigid-skin`, the same host pipeline writes one `SKIN` section whose
vertices are each fully weighted to joint zero, then reloads and materializes
it through the target implementation before publishing. This deliberately
tests the section contract without claiming that the bounded OBJ source can
express an authored rig. When paired with `--scene-root`, it also emits an
identity `SKEL` joint binding. The glTF/GLB importer supplies exact general-N
spans, weights, hierarchy-node bindings, and inverse-bind matrices to those
same serializers.
With `--morph-target DX DY DZ`, it writes one `MRPH` section containing a
single position delta for model vertex zero, then reloads and materializes it
through the target implementation. This gives bounded OBJ builds an explicit
round-trip fixture without inventing morph semantics that OBJ cannot express;
the glTF/GLB importer populates the same sparse target representation.

With `--animation-offset DX DY DZ`, the converter writes one pointer-free
`ANIM` section containing a two-key linear translation track for the explicit
scene root. The section carries a finite clip interval, canonical scalar,
vector, quaternion, or Boolean keys, typed channel ordinals, transform
fallbacks, rotation modes, and visibility fallback state.
`pvr_chunk_animation_section_open()` admits the whole section before
publication; indexed accessors expose its transform and track records, and
`pvr_chunk_animation_section_materialize()` fills caller-owned canonical keys
and existing animation runtime bindings. ANIM retains quaternion,
XYZ Euler, or ZXY Euler tracks and explicit incoming and outgoing cubic
Hermite tangents. Euler values stay as radians through interpolation over
shortest angular arcs and become normalized quaternions only at the
sampled-pose boundary. Sampling, blending, events, and playback remain the
responsibility of `dc/animation.h`; the asset layer owns no clock, worker, or
alternate evaluator. The glTF/GLB importer uses the same section for authored
STEP, LINEAR, and CUBICSPLINE TRS clips. Quaternion values are normalized
while their derivative tangents remain unnormalized. Authored morph-weight
channels use the separate `WGHT` instance-binding section described above.

The optional `libLZ4.a` addon provides full upstream LZ4 block, high-
compression, Frame, and xxHash APIs plus `pvr_chunk_asset_lz4_decode()`. The
converter's `--emit-asset --lz4-vertices` mode emits one independent LZ4 Frame
for the cold vertex partition while leaving the usually smaller polygon/state
partition directly readable. Applications that never link `libLZ4` retain the
raw-container path and pay no LZ4 code or runtime-memory cost.

A dictionary is not required. It is most useful for many small related assets,
and only its final 64 KiB can participate in LZ4 matches. The header records a
dictionary identifier without embedding dictionary bytes; the application
may share one caller-owned dictionary across many models. Keeping that hot
history in ordinary system RAM is the default: expansion-bus SRAM adds bus
ownership and transfer latency but does not make SH-4 dictionary lookups
faster.

For assets laid out on a disc, `pvr_chunk_asset_read_direct()` adds an
explicit, bounded input path. It can issue direct GD-DMA into aligned system
RAM, or stage each command-sized piece in a caller-owned GAPS SRAM lease and
move it with timed G2-DMA. The latter path reports separate GD and G2 timing,
never allocates the 32 KiB bridge window implicitly, and requires the caller
to retain the lease and exclusively own generic G2 channel CH2 or CH3 for the
duration of the call. Both paths validate the exact logical (unpadded)
container after transfer; the sector-rounding tail is not parsed. The
resulting view can feed any of the three decoder policies below.

The decoder supports three policies over the same checked frame: a synchronous
callback, a manually stepped state with a positive output-byte budget, and a
separately linked adapter for the shared KOS fiber-service executor. The
adapter allocates its fixed job ring only when created, borrows an application-
selected fiber stack, and yields between decode steps. It creates neither an
executor nor a thread. Executor shutdown converts active and queued work into
terminal cancellation before returning.

For a complete resident frame, use `pvr_chunk_asset_lz4_decode_direct()`.
Independent dictionary-free blocks go straight into the destination. Pass
`pvr_chunk_asset_lz4_decode_for_loader` to libPVR for the host section CRC check.
On Dreamcast both paths use the raw Block decoder and accept linked or
dictionary frames without computing hashes.

Default jobs allocate private scratch before submission. To bound queue
memory, [give the service one scratch arena](../../addons/libLZ4/README.md#choosing-a-frame-path)
and prepare jobs with `pvr_chunk_asset_lz4_job_create_for_service()`.
Steps allocate nothing on the heap. Normal service execution yields after
completed, failed and cancelled jobs. Shutdown drains cancellations before
returning. Oversized frames fail admission with `EFBIG`.

Applications can inspect advertised frame requirements with
`pvr_chunk_asset_lz4_get_requirements()` and opt into per-decoder limits through
the state/job `*_create_with_limits()` functions. The example now uses
`PVR_CHUNK_ASSET_LZ4_LIMITS` for independent blocks at most 64 KiB and
a scratch cap of 131076 bytes. The SH-4 decoder uses only 65536 bytes. Oversized or linked frames fail with EFBIG
before scratch allocation; small wrapper/context allocations can precede
that check. Original entry points retain general frame compatibility. The
query reads headers, not payloads, and its scratch count excludes all other
heap overhead and borrowed buffers. This is not a total/queued-memory budget.

An output budget bounds bytes published during one cooperative step. The Frame
decoder may internally decompress a complete block while satisfying a smaller
destination; a large budget can process multiple blocks. The converter fixes
blocks at 64 KiB and makes them independent. Neither the output budget nor that
converter setting constitutes a CPU-time or input-work limit for arbitrary
accepted frames.

### Hierarchies

`pvr_chunk_hierarchy_traverse()` composes caller-owned nodes in array order.
Every parent must precede its child, while `PVR_CHUNK_NODE_NONE` identifies a
root. This topological representation rejects cycles and forward references
without recursion, allocation, or a hidden visited bitmap. NULL model views
are allowed for transform-only grouping nodes.

The caller supplies one `matrix_t`-aligned world matrix per node. The complete
structure is validated before the first workspace write or callback. On
Dreamcast the composition path reaches SH4ZAM through `mat_compose()`; host
tests retain the portable scalar implementation. A callback may continue,
request a successful early stop, or report failure with errno.

Node policy remains explicit in the same caller-owned array. Hidden nodes are
composed so their children retain the correct parent transform, but they do
not invoke the visit callback. A prune-children node is composed and visited;
all descendants are skipped even when the topological array does not store a
subtree contiguously. Translation, rotation, and scale suppression applies to
TRS poses through `pvr_chunk_hierarchy_traverse_poses()` before matrix
construction. Static or already-built matrix inputs must have those component
choices canonicalized by their producer, avoiding an ambiguous matrix
decomposition for reflection, negative scale, or shear.

CHNK hierarchy sections use fixed little-endian, pointer-free `HIER` records.
Every node stores one parent index, model ordinal, policy word, and 4x4 local
transform. HIER admits only documented policy bits.
On the host, `pvr_chunk_scene_hierarchy_open()` verifies framing, reserved fields, header
and node checksums, finite matrices, and parent-before-child order before
publishing a view. `pvr_chunk_scene_hierarchy_bind()` then resolves ordinals
through an explicit caller-owned model table into caller-owned runtime nodes.
Transform-only nodes are represented by the stable no-model ordinal. The
binding path allocates nothing, retains no hidden state, and rejects output
overlap with the serialized source.

Canonical CHNK scene assets can join those pieces without application-side
pointer reconstruction. `pvr_chunk_scene_asset_open()` requires one directly
readable model table and hierarchy. The host verifies both payload CRCs and every
typed model-table ordinal against the enclosing container. It checks every
hierarchy model ordinal and verifies layer strip ranges, UV source counts
and layer associations against the decoded geometry. The default target
loader uses these bindings directly.
`pvr_chunk_scene_asset_workspace_query()` combines all unique persistent stream
decode requirements into one aligned nonoverlapping span, while
`pvr_chunk_scene_asset_load()` fills caller-owned contiguous model and node
arrays and binds the final hierarchy atomically. Model views selecting one
compressed or unaligned stream share the same decoded workspace slice. Models
that still report a host-canonicalization requirement are rejected before
publication, so a canonical scene never retains import-only cross-hierarchy
execution state.
The helper owns no allocation, decoder, animation state, renderer, list, or
scene lifecycle; applications that need encoded scene metadata can continue
using the individual generic section APIs.

The host scene IR can lower an already resolved cross-hierarchy draw schedule
before serialization. Source topology is retained as transform-only pose
anchors, while ordinary draws become identity children appended in exact
execution order. This keeps transform animation attached to one source node
instead of cloning its tracks. The matching animation serializer appends
identity transform bindings for those proxies and aliases each source node's
visibility channel. A companion morph serializer remaps each source node/model
binding to every matching surviving draw proxy. Capture/replay commands exist
only while the importer resolves the schedule and are absent from CHNK. Static
descendant pruning becomes omission of affected draw proxies, allowing a
pruning node to retain its own scheduled model draw without reintroducing
runtime deferred execution. MODL records let those scheduled model
segments share their source vertex stream.

Cross-node deformation is canonicalized through the same complete-pose model.
The host scene IR accepts unordered contributions keyed by model vertex and
producing hierarchy node, validates each node and inverse-bind matrix, merges
duplicate vertex/source pairs, sorts the resulting skeleton by node, remaps
all influences, and uses deterministic largest-remainder quantization so every
vertex sums exactly to 65,535. A rigid reference is represented by one full
weight; staged multi-node accumulation becomes an ordinary general-N skin.
The glTF skin importer uses this canonicalizer as its sole weight emission
path. Both cases serialize into the existing SKIN and SKEL sections, so the
target still evaluates a complete pose before rendering and needs no
intermediate vertex-result protocol.

### Rendering boundary

The stream layer describes and validates model data; it does not own PVR scene
or list state. Rendering builds on the existing checked material, geometry,
frustum, texture, and sink interfaces. This keeps asset lifetime separate from
scene lifetime and permits the same validated model to target direct, buffered,
or caller-owned geometry output.

`pvr_chunk_model_emit()` provides the first bounded rendering bridge for
ordinary one-volume strips. It performs a complete support and capacity
preflight, decodes persistent polygon state, assembles canonical vertices in
caller-owned workspace, projects them through the checked SH4ZAM-backed
geometry path, and emits through an existing sink. Chunk texture identifiers
are resolved explicitly by a caller callback because the stream does not own
the texture surface, layout, or VRAM address. See [Chunk model rendering](#chunk-model-rendering) for
the state, callback, default-vertex, and failure contracts.

`pvr_chunk_model_emit_prepared()` has the same rendering and failure contract,
but resolves both preflight and emission references through the constant-time
plan. Prepared variants cover ordinary, two-volume, and modifier-volume
emission; they neither change model bytes nor introduce a second render path.

### Draw caches

Frequently drawn ordinary-strip models can move compact decoding entirely out
of the frame loop with `pvr_chunk_model_cache_query()` and
`pvr_chunk_model_cache_build()`. The query reports one deterministic,
32-byte-aligned caller-owned footprint. The build walks an admitted prepared
model once and retains decoded strip state, assembled PVR-native vertices,
canonical position/normal pairs, and original model indices. The completed
cache does not retain or read either Chunk source stream.

`pvr_chunk_model_cache_emit()` copies one already assembled strip at a time to
the caller's maximum-strip workspace, optionally resolves a skin, morph, or
other deformation result by original vertex index, applies optional per-frame
vertex policy such as lighting, projects it, and publishes through the existing
geometry sink. Material and texture resolution remains an explicit strip
callback, and scene/list ownership remains with the application. The cache
creates no allocator, worker, fiber, texture namespace, or retained renderer.

#### Prepare-once ordinary draws

For repeated draws of immutable storage, call
`pvr_chunk_model_cache_draw_prepare(&cache, &draw)` once after building or
materializing an ordinary cache, then use `pvr_chunk_model_cache_draw_emit()`.
The caller-owned `pvr_chunk_cache_draw_t` snapshots the descriptor and borrows
its storage. Admission validates layout, strips/bounds, and every base
deformation record before publication. Failed admission leaves the destination
unchanged. No allocation or global registration occurs.

The draw snapshot and its storage must remain immutable and alive across all
draws and callbacks. Rebuild and prepare again after changing storage. Do not
manufacture or edit the draw structure. This is an explicit lifetime contract,
not a security seal or an automatic mutation detector. The older checked
`cache_emit`/`cache_emit_filtered` APIs remain available and unchanged in their
validation behavior.

| Work | Prepared draw path |
| --- | --- |
| Cache layout, strip topology/bounds, base deformation validation | Once at preparation |
| Transform validity, workspace/output capacities and overlaps | Each draw |
| Full deformation copy and validation | Only when a resolver produces changing data |
| Projection input/result validity, positive usable W | Each emitted vertex |
| Scene/list readiness and sink publication | Each submitted strip |

Without a resolver, preparation/lighting callbacks borrow the admitted base
deformation directly; without either vertex callback, the source-index array
is not read. Canonical projection updates XYZ in the workspace directly,
without restaging a full packet or repeating matrix/command/layout checks for
each strip. It still preserves XMTRX, including on rejection. No partial
failing strip reaches the sink; previously emitted strips and progress remain
visible. The ordinary cache-to-workspace copy and sink transfer still exist.

The `chunk_scene` example prepares each cooked cache at load time and uses this
path for both host golden tests and target frames. The packer verifies CRCs before deployment. Two-volume and modifier
caches have parallel admitted paths below. Ordinary toon/outline policies also
reuse this draw view, as does wireframe; two-volume toon reuses the parallel
two-volume draw view.
This removes identifiable repeated work; hardware throughput still requires
measurement and is not inferred from host or emulator correctness tests.

Wireframe callers can use `pvr_chunk_model_cache_draw_emit_wire()` with the
same admitted ordinary draw view. It skips full cache/base-deformation rescans
and borrows immutable deformation records when no resolver is supplied.
Memory-sink worst-case capacity is still calculated from strip counts each
draw, and changing frustums, profiles, workspaces, sinks and callback results
remain checked. The checked wire API also avoids validating the cache a second
time merely to calculate sink capacity. Admitted SPLIT/DROP draws reuse up to
three original homogeneous X/Y/W positions, retaining clipping, interpolation
and perspective division separately for each edge. Admitted ASSUME_VISIBLE
draws reuse projected positions instead. Both use the same transform arithmetic
on misses. Reuse is cleared per strip and after `begin_strip`, while
edge flags/colors and expansion remain per-edge. This requires no new caller
workspace or allocation and preserves valid-prefix errors and XMTRX. The
`chunk_wire` example uses this path; workspace contents after drawing remain
unspecified. Fewer projected endpoints are not a measured hardware speedup.

On 2026-09-19 the cache regression suite passed GCC 14 GNU17/strict C23,
Apple Clang strict C2x, and Clang ASan/UBSan. Differential tests cover every
combination of ordinary vertex callbacks, filtering, multi-strip success and
partial progress, malformed admission, overlapping buffers, capacity failures,
changing NaN data, and invalid W. Geometry, converter, and scene-integration
host regressions passed. The SH-4 integration fixture and `chunk_scene`
reported PASS in Flycast interpreter and dynarec modes. The integration
fixture explicitly checks XMTRX after successful and rejected prepared draws.

#### Admitted ordinary toon and outline policies

An ordinary `pvr_chunk_cache_draw_t` prepared as above can also be passed to
`pvr_chunk_model_cache_draw_emit_toon()` and
`pvr_chunk_model_cache_draw_emit_outline()`. These are explicit alternatives to
the existing checked policy emitters. They do not rescan immutable cache
layout, strip bounds, or base deformation records each frame. The draw and
borrowed storage must remain immutable and alive throughout every callback.

Without a deformation resolver, these paths read base normals/positions
directly from the cache instead of copying every deformation to scratch.
The deformation workspace remains required at its original size/alignment,
but is not populated in this case; scratch contents are not output. A resolver
still receives a mutable copy and its result is checked. Assembly only reads
source indices for callbacks; toon subdivision also reads them to retain
reference provenance. Generated vertex packets still require mutable scratch.

Profiles, lights, matrices, frusta, workspace ranges, capacity, callback output,
and generated geometry remain dynamically checked. Smooth shading, flat face
normals, IGNORE_LIGHT, threshold subdivision, outline expansion, strip winding,
and all three clipping policies retain their checked-path behavior. Visible
triangles use private in-place projection without redundant stream/matrix/
command validation or packet staging. Intersecting triangles continue through
the existing checked clipping implementation. XMTRX is preserved on success
and failure. No partially projected triangle is submitted; earlier published
triangles and the established progress counters remain visible on failure.

The `chunk_toon` example admits once after cache construction and uses these
entry points for both frame passes. No allocation, retained renderer state,
automatic profile caching, or graphics-library extraction is introduced.

Validation includes the shared host/SH-4 `toon-draw-fixtures.h` differential
fixture: smooth/flat/unlit strips, clipping policies and visibility regions,
callback combinations, buffer guards, unchanged borrowed deformation scratch,
dynamic failures, and partial progress. The cache suite passed GCC 14 GNU17
and strict C23, Apple Clang strict C2x, and Clang ASan/UBSan; standalone toon
and geometry suites also passed. The SH-4 build and integration fixture passed
in Flycast interpreter and dynarec modes with XMTRX checked after every draw.
Physical-hardware correctness and throughput remain separate validation gates.

Two-volume models use the parallel
`pvr_chunk_model_two_volume_cache_query()`,
`pvr_chunk_model_two_volume_cache_build()`, and
`pvr_chunk_model_two_volume_cache_emit()` path. It preserves untextured
two-volume packets at their 32-byte size and textured packets at their 64-byte
size instead of charging every model for a maximum-sized union. Both layouts
retain the same canonical deformation/index sidecar and callback ownership as
the ordinary cache.

#### Prepare-once two-volume draws

`pvr_chunk_model_two_volume_cache_draw_prepare()` admits either two-volume
layout into a caller-owned `pvr_chunk_two_volume_cache_draw_t`.
`pvr_chunk_model_two_volume_cache_draw_emit()` then skips repeated immutable
layout/strip/bounds/base-deformation scans, with the same lifetime, filtering,
partial-progress and dynamic-validation contract as the ordinary admitted
path. The snapshot and backing storage must remain immutable; reprepare after
rebuilding storage. The older checked entry points remain available.

Without a per-frame prepare callback, native 32/64-byte packets are copied
directly into the packed workspace and their command/position fields are
updated without an intermediate maximum-sized union. With a prepare callback,
the full temporary union is deliberately retained: unused bytes above a
32-byte color packet are zeroed and writable by that callback, and are never
copied into a neighboring packet. Source indices are read only for callbacks;
full deformation records are copied and revalidated only for resolvers.

Both ordinary and two-volume admitted paths use the same private packed-XYZ
projector. It reads/writes only the three position floats, preserving colors,
UVs and other payload. Matrix/range/command validation is performed by the
admitted caller, not repeated for each strip; changing positions, projected
results and usable positive W remain checked. Sink-format matching and sink
publication checks remain in place. This path does not apply to sprites or
modifier packets, which have different position layouts.

Two-volume regression fixtures compare all eight callback combinations in
both formats byte-for-byte against checked emission, guard packed-buffer
tails, and exercise filtering, malformed admission, format/capacity/overlap
errors, NaN callbacks, invalid W, and multi-strip partial failures. The SH-4
integration example also checks both formats and temporary-union behavior,
including XMTRX restoration after successful and rejected draws. These are
correctness fixtures, not physical-hardware throughput measurements.

The two-volume extension passed the cache suite under GCC 14 GNU17/strict C23,
Apple Clang strict C2x and ASan/UBSan on 2026-09-19, plus the geometry, scene
integration and converter host regressions. Both Flycast interpreter and
dynarec printed the two-volume integration PASS line. No upstream SH4ZAM
source changes or serialized-cache format changes were required.

#### Admitted two-volume toon policy

The same `pvr_chunk_two_volume_cache_draw_t` can be passed to
`pvr_chunk_model_two_volume_cache_draw_emit_toon()`. It skips full immutable
cache validation and borrows base deformation records when no resolver runs.
The snapshot and backing storage must stay immutable throughout the draw,
including callbacks; reprepare after rebuilding storage. The existing checked
toon API remains available.

Resolver output is copied to scratch and validated. Without a resolver,
deformation scratch remains required at its original capacity/alignment but
is not populated; its contents are not output. Mutable normal transforms,
lighting/modulation profiles, frustums, callback vertices, workspace ranges
and sink capacity remain checked. Smooth/flat/unlit shading, band splitting,
both color/UV sets, and all three clipping policies are unchanged. Generated
union vertices are packed to 32-byte color packets before projection or
submission; textured packets remain 64 bytes. XMTRX is preserved.

Shared host/SH-4 regressions compare this entry point with checked emission
byte-for-byte, including callback counts, errno, progress, output guards and
dynamic rejection cases. Independent color/UV, position and clipped-area
checks remain alongside the differential tests. Avoided scans and copies are
not a measured physical-hardware throughput claim.

Every cached ordinary or two-volume strip also retains the exact object-space
AABB of its admitted reference-pose vertices. The filtered emission variants
invoke caller policy before resolving deformation, preparing a material,
projecting vertices, or publishing output. Static models can classify the
retained box directly with `pvr_chunk_cached_strip_classify()`. A skin, morph,
or other resolver may move vertices beyond the retained reference bound, so
dynamic callers must use a conservative current-pose decision or emit the
strip. `pvr_deform_bounds_calculate()` supplies a whole-pose sphere for model-
level policy; strip-level deformation bounds remain caller policy. This adds
useful sub-model culling without hiding a scene, frustum, pose, or traversal
owner inside the cache.

The model-level `center` and `radius` are consumed by
`pvr_chunk_model_classify()`. It transforms all six homogeneous frustum planes
back into model space and classifies the retained sphere before any stream
walk, vertex lookup, material callback, or projection. `PVR_FRUSTUM_OUTSIDE`
therefore rejects a static model immediately, while `PVR_FRUSTUM_INSIDE`
allows a later renderer to omit per-triangle clipping. Deformed content can
calculate a bound that encloses the complete current pose with
`pvr_deform_bounds_calculate()` before relying on either optimization.

Modifier-volume models use `pvr_chunk_model_modifier_cache_query()`,
`pvr_chunk_model_modifier_cache_build()`, and
`pvr_chunk_model_modifier_cache_emit()`. Admission expands triangles, quads,
and alternating-winding strips through the same topology walker as immediate
emission. The cache retains one 64-byte modifier packet per resulting triangle,
three canonical deformation/index entries, bounded triangle user words, and
the final-triangle boundary for each source volume. Runtime configuration still
selects the modifier list, culling, and include/exclude-last mode; the cache
does not capture scene state. Legacy polygon-cache control records remain
unsupported because these explicit caches replace their hidden global-state
purpose directly.

#### Prepare-once modifier-volume draws

Call `pvr_chunk_model_modifier_cache_draw_prepare(&cache, &draw)` after building
or materializing a modifier cache, then use
`pvr_chunk_model_modifier_cache_draw_emit()`. The caller-owned
`pvr_chunk_modifier_cache_draw_t` follows the same immutable snapshot/storage
lifetime contract as ordinary and two-volume draws. Admission validates the
entire triangle/corner/user-word layout, volume boundaries, and every base
deformation once. Failure leaves the destination unchanged.

The admitted emitter borrows the three contiguous base deformations directly
unless a resolver needs mutable copies. Source indices are read only for
callbacks. Matrix, configuration, sink, capacity, and buffer-overlap checks
remain per draw; resolver output remains validated. A dedicated private
projector checks all three changing corner positions and projected results,
including usable positive W, before updating XYZ in the 64-byte workspace.
It avoids generic stream revalidation and full-packet projection staging,
preserves all other packet fields, and restores XMTRX on success or failure.
The cache-to-workspace copy and sink transfer remain necessary.

The existing publication helper still emits each triangle with its appropriate
OTHER/include-last/exclude-last mode and checks transient scene/list readiness.
A failed triangle never reaches the sink. Previously published triangles and
completed-volume counts remain visible; a mid-volume failure does not count
that volume as complete. The original checked emitter remains available.

The modifier extension passed GCC 14 GNU17/strict C23, Apple Clang strict C2x,
and Clang ASan/UBSan cache tests. Differential coverage includes all callback
combinations, each rejected corner, partial-volume progress, both final modes,
malformed admission, and dynamic range/capacity/configuration failures.
Geometry, converter, and scene-integration regressions passed, as did the
SH-4 build and integration fixture in Flycast interpreter and dynarec modes.
These are correctness checks, not physical-hardware throughput measurements.

`pvr_chunk_model_emit_two_volume()` provides the parallel bounded bridge for
inside/outside parameter strips. It keeps primary and secondary texture and
material state distinct, expands two UV sets, projects complete 32-byte or
64-byte PVR vertices, and publishes through a format-bound sink. The complete
stream must use one output layout per call; mismatch, insufficient workspace,
or insufficient memory capacity fails before callbacks or output.

`pvr_chunk_model_emit_modifiers()` expands triangle, quad, and strip volume
records into independent `pvr_modifier_vol_t` packets. It preserves winding,
retains bounded per-triangle user words for an optional callback, projects all
three positions, and terminates every nonempty volume record with an explicit
include or exclude header policy. The application still owns scene and list
lifetime.

Volume records are also available without entering the render path.
`pvr_chunk_volume_iterator_init()` validates the complete record before
publication, and `pvr_chunk_volume_iterator_next()` expands its triangle,
quad, or strip topology one triangle at a time. Quad splitting, alternating
strip winding, reversed strips, and zero to three per-triangle user words use
the same implementation as modifier rendering and prepared modifier caches.
This makes the volume stream directly usable as caller-owned collision or
query geometry without duplicating its framing rules.

The ordinary emitter also decodes compact bump-material records. Their two
signed-normalized basis vectors remain in persistent render state and reach
both strip callbacks. A vertex-policy callback is mandatory while the basis is
active because the model does not own light direction or bump strength. KOS's
existing bump texture and packed offset-color facilities remain the final
application-controlled material step.

### Failure contract

Invalid arguments report `EINVAL`. Truncated, unknown, inconsistent, non-finite,
or out-of-range model contents report `EILSEQ`. Arithmetic that cannot be
represented by the host `size_t` reports `ERANGE`. The optional information
result is initialized to zero before validation and is published only after the
entire model succeeds.

## Chunk model texture and material binding

Chunk polygon streams store small texture identifiers rather than VRAM
addresses. The resource-binding layer resolves those identifiers into existing
checked PVR texture surfaces while keeping the namespace, allocation, and
lifetime policy in application-owned memory.

### Texture tables

`pvr_chunk_texture_table_t` is a bounded array of identifier, palette, and
surface bindings. Identifiers must be strictly increasing, so an admitted
`pvr_chunk_texture_table_view_t` provides deterministic logarithmic lookup
without allocating an index.

Table admission checks:

- the complete array address range;
- the 13-bit identifier range and strict ordering;
- checked surface metadata and an allocated 64-bit VRAM binding;
- capacity against both the encoded surface size and remaining VRAM; and
- palette selection: zero for ordinary textures, 0-3 for 8-bit palettes, and
  0-63 for 4-bit palettes.

The view borrows both the entries and their surfaces. They must remain
immutable while a Chunk model emission uses the view. Releasing or rebinding
a surface first invalidates the application contract; KOS does not retain the
surface or hide a reference-counted texture manager.

### CHNK resource manifests

CHNK assets may carry a pointer-free `RSRC` resource section. Its strictly
sorted entries contain only the same stable 13-bit texture identifiers used by
the polygon stream plus primary/secondary usage bits. It deliberately stores
no path, live pointer, VRAM address, palette policy, or allocator state.

On the host, `pvr_chunk_resource_section_open()` checks framing, reserved bytes, ordering,
identifier ranges, and both checksums. The indexed accessor and binary search
then allow loaders to enumerate requirements before model rendering.
`pvr_chunk_resource_section_validate_model()` proves that the manifest exactly
matches every texture record, while `validate_table()` proves that a caller's
already-admitted surface table covers the manifest.

Fixed-slot users can pass the same view to
`pvr_chunk_resource_section_prepare_residency()`. It pins each identifier
through the existing residency adapter and palette callback rather than
creating another cache. Successful pins remain caller-owned and are released
with `pvr_chunk_residency_binding_release()`. Applications which omit the
section continue to use model scanning and pay no manifest storage or work.

### Material resolution

`pvr_chunk_material_resolve()` copies an application-supplied polygon context,
applies the Chunk draw state, and publishes an ordinary checked
`pvr_material_t`. The base context continues to define policy that model data
does not own, including the target list, depth comparison and writes, clipping,
fog, texture environment, and color clamping.

The resolved compact state supplies:

- source and destination blending;
- primary and secondary texture identifiers;
- surface format, dimensions, address, and mipmap presence;
- filter, mip bias, UV flip and clamp, and supersampling;
- alpha use, flat or Gouraud shading, double-sided culling; and
- specular-header enablement.

Missing identifiers report `ENOENT`. Invalid model state, mutated surface
metadata, incompatible one/two-volume contexts, and invalid palette or mip
state leave the destination material unchanged.

### Resolved contexts and material roles

`pvr_chunk_material_resolve_context()` exposes the same checked result before
header submission: a copied polygon context plus its compile flags. It shares
the regular resolver's mapping and checked compiler, including two-volume
validation. Failure leaves the destination unchanged. The ordinary material
resolver still compiles only once and does not copy an extra output context.
Resolve during preparation and reuse the result while draw policy and resource
bindings remain unchanged; there is no need to repeat that validation for each
recipe step.

This connects resource identifiers to the existing compound-material APIs:

- Resolve a mipmapped surface, then pass its context and flags to
  `pvr_material_compile_trilinear()`.
- Resolve color and bump inputs separately from a texture table, then pass
  their contexts to `pvr_material_compile_bump()`. The recipe uses one shared
  compile mask: require equal flags or deliberately choose a common sampling
  policy, rather than silently merging different supersampling requirements.
- Resolve surface and lightmap/emissive inputs separately, then pass their
  contexts and individual flags to `pvr_material_compile_lightmap()` or
  `pvr_material_compile_emissive()`. Replay the prepared geometry with layer UVs
  and unlit tint; lightmap alpha must be 255 and emissive alpha zero.

The recipe compilers retain their narrower profile checks; successful context
resolution alone does not guarantee recipe admission. Callers retain scene,
list, clipping, UV generation and matching-coverage responsibilities. The
[material recipe example](../../examples/dreamcast/pvr/material_recipes) resolves
two distinct texture identifiers and checks its resulting TA packets against
independently configured contexts before rendering.

Resolved contexts borrow VRAM addresses. They neither pin resources nor retain
a table: keep allocations valid through render completion and resolve again
after rebinding. Residency users must explicitly pin every recipe input,
including auxiliary textures absent from the model's own resource manifest.

Texture identity is not a shading role. One resource may serve different roles
in different draws. Unlit and environment-map vertex policies already exist;
this API does not introduce per-material authored role metadata, automatic
shader selection, another material manager, or a model-format revision.
The layer recipes provide explicit lightmap/emissive composition. Authored
unlit base-color import is supported; importing auxiliary roles and selecting
their recipes from serialized assets remain separate work.

### Auxiliary layer preparation

`pvr_chunk_material_layer_t` is optional caller-owned metadata for one textured
lightmap or emission input: role, existing texture/sampler state, RGB tint, and
two affine UV rows. It does not assign a global role to a texture identifier,
allocate storage on every strip, or change any serialized model/cache layout.
Applications associate the descriptor with their selected draw/material.

Pass an already-resolved surface plus the layer descriptor and existing texture
table to `pvr_chunk_material_resolve_layer()`. The helper resolves the auxiliary
surface, including palette and texture address conventions, and calls the
existing checked recipe compiler. Surface and layer sampling flags remain
independent; the surface's stream mip override cannot leak into the layer.
Unsupported trilinear/bump/two-volume/coverage combinations remain errors under
the recipe contract. Failure preserves the previous recipe. All input storage
must be disjoint from output and remain valid while used.

For the recipe's auxiliary step, supply canonical geometry and the chosen UV
set to `pvr_chunk_material_layer_prepare_vertex()`. It maps UVs, supplies the
unlit constant tint, sets role-specific neutral alpha, clears offset color, and
copies command, position and depth unchanged. It supports in-place use and
leaves output unchanged on invalid metadata. The host also checks for
nonfinite UVs and mapped overflow.
The same helper works after raw or prepared geometry generation. It does not
select a UV attribute set, run lighting, clip geometry, or submit anything.
UV mapping must follow the same clipped geometry; never rerun surface lighting
on the layer or multiply the tint by the already-lit surface color.

Use identity rows `{{1,0,0},{0,1,0}}` when no UV transformation is needed, and
`0x00ffffff` for an untinted layer. Lightmap vertex alpha is 255, emission alpha
is zero, independent of the source surface opacity. Constant-color vertex
tests cover a nonidentity transform; the example checks headers against an
explicit-context reference and verifies position/depth preservation on target.

Preparation adds no allocation, worker, scene owner, resource pin or hidden
cache. Pin **both** resource inputs until rendering completes. The existing
RSRC manifest still describes only texture usage in the polygon streams and
does not automatically pin a layer supplied out of band. The descriptor is
not a binary asset record: per-material association, independent UV-set data,
and importer/loader validation are required before auxiliary glTF materials
can be admitted. Those imports remain rejected until that path is implemented.

The [LAYR section codec](#material-layers) now provides pointer-free
model/source-strip associations, explicit serialization, immutable lookup and
model-array bounds validation. It decodes into the same runtime layer type.
Required CHNK layer sections are consumed by the explicit layer-aware scene
loader and rejected by geometry-only loaders. Table validation and auxiliary
pin preparation share the ordinary residency adapter. Independent UV-set import
and automatic recipe selection remain separate work.

### Renderer integration

`pvr_chunk_material_binding_t` copies the base context and admitted table view
into a small caller-owned callback adapter. Its begin-strip callback resolves,
compiles, and submits exactly one material header through either the current
PVR list or an explicit buffered list. It can be passed directly to
`pvr_chunk_model_emit()` and `pvr_chunk_model_emit_two_volume()`.

The adapter never begins or finishes a scene or list. It owns no texture,
model, namespace, material cache, allocator, thread, fiber, clock, or callback
dispatcher. Applications that need persistent material caching or a different
asset lookup policy can continue supplying their own begin-strip callback.

`pvr_chunk_environment_map_binding_t` composes with that boundary rather than
creating a second renderer. It forwards material setup, derives view-space
normals from a copied inverse-transpose matrix, generates UVs only for marked
environment strips, and then runs an optional application vertex callback.
Per-reference normals override indexed vertex normals so discontinuous hard
edges remain discontinuous. It allocates nothing and retains neither the
source matrix nor render storage.

### Fixed-slot residency integration

`pvr_chunk_residency_binding_t` connects the same material resolver to an
opt-in `pvr_txr_residency_t` without making the model renderer own texture
streaming. The caller provides parallel arrays for sorted texture bindings and
generation-checked residency handles.

Before opening the destination PVR list,
`pvr_chunk_residency_binding_prepare_model()` scans the admitted polygon stream
and pins every distinct texture identifier it references. Several models can
accumulate into one binding for a render. Missing, still-loading, or excess
textures therefore fail before geometry emission rather than from a later
strip callback after part of a list is already visible.

The matching begin-strip adapter resolves only from that pre-acquired set and
submits through the existing current-list or buffered-list material path. It
does not perform cache acquisition, eviction, upload, or waiting. After the PVR
render which can sample those materials is complete,
`pvr_chunk_residency_binding_release()` releases every held pin.

All slots in one residency cache have the same surface layout. An optional
preparation-time callback supplies the global palette-bank selector for each
identifier when that layout is 4-bit or 8-bit paletted, including PAL4 and
PAL8 VQ. VQ codebooks holding 16-bit texels need no global palette. The bridge
allocates no memory and creates no thread, transfer request, model copy, or
scene owner.

## Independent Chunk UV source sections

UVST stores independent per-reference UV coordinates and associations with LAYR
material-layer entries. It complements the existing caller-owned runtime UV
source and ordinary prepared-cache paths; it does not change Chunk model
streams, LAYR bytes, or cache packet layouts.

One source describes every ordinary source-strip reference of one ordered
model view. Coordinates are in source order, before reversed-strip winding
correction. Repeated position indices can therefore have different coordinates
at seams. Values are finite IEEE binary32 pairs and may be negative or repeat
outside `[0,1]`.

Each binding selects a source for one LAYR entry ordinal. Several entries can
share one source, and one model can have several sources. A bound entry's affine
rows operate on the selected independent coordinates; an unbound entry retains
canonical coordinates. LAYR's own UV-source byte stays zero. UVST is the explicit
additional association, not a reinterpretation of standalone LAYR.

### Admission and explicit runtime binding

CHNK section type 17 (`PVR_CHUNK_ASSET_SECTION_UV_SOURCES`) must carry
`PVR_CHUNK_ASSET_SECTION_REQUIRED`. Its feature is
`PVR_CHUNK_ASSET_FEATURE_UV_SOURCES`; assets also containing LAYR require
`PVR_CHUNK_ASSET_FEATURE_MATERIAL_LAYERS`. Consumers must acknowledge both.
Acknowledgment only checks understood section requirements: it does not decode
or validate the UV payload or its model/layer relationships.

Geometry-only and LAYR-only scene loaders reject this required
feature with `ENOTSUP`, before geometry decoding. They must not silently render
with canonical UVs instead.

`pvr_chunk_scene_asset_load_layers_uv()` admits scenes with both associations.
It requires exactly one raw, directly readable LAYR and UVST section, validates
their framing before invoking a geometry decoder, and validates all UV/model/
layer relationships before publishing the hierarchy. Missing metadata reports
`ENOENT`, duplicates `EILSEQ`, and compressed/non-direct metadata `ENOTSUP`.
The existing scene workspace query is unchanged: metadata views borrow the
immutable asset bytes, while UV expansion remains explicit. Decode only sources
that will be used, and share them among the corresponding layers.

Both metadata outputs are preserved on failure. If a geometry decode or
model-dependent semantic check fails after loading begins, model/node outputs
are cleared and no hierarchy is published; decoder writes to workspace may
remain. Aliased UV metadata outputs are rejected before writing them or decoding
geometry. No textures, passes, runtime UV arrays or scene lifecycle are created
by loading. A caller choosing this API must consume the returned associations
when rendering. Auxiliary glTF material import remains separate work.

For a scene, the new loader performs steps 1-3 below for directly readable
metadata and the existing geometry workspace. For custom section consumers,
the equivalent explicit load-time sequence is:

1. Open the CHNK container, acknowledge its required features, and decode its
   sections into disjoint caller-owned storage using the section codec APIs.
2. Open the LAYR and UVST sections and admit the ordered model views.
3. Call `pvr_chunk_uv_section_validate_layers()` with those views. It rechecks
   both sections, all layer ranges, full-model source coordinate counts, and
   each bound layer's model identity. Before uploading packaged images, use
   `pvr_chunk_layer_section_validate_images()` to verify that TEXS covers all
   auxiliary texture identifiers. Actual surface/recipe validation stays in
   the existing texture-table and material-binding APIs.
4. For a layer entry, use `pvr_chunk_uv_section_find()`. `ENOENT` selects the
   canonical path. Otherwise query that source's identity/count with
   `pvr_chunk_uv_section_source_get()`, then decode its coordinates with
   `pvr_chunk_uv_section_decode()`.
5. Bind decoded coordinates with `pvr_chunk_uv_source_init()` and use the
   existing UV-aware renderer or prepared-cache builder. Apply the selected
   layer's filtering and affine/material policy through their existing hooks.

Decoded sources can be shared among layers. They cost eight bytes per reference
plus the runtime strip index (twelve bytes per strip on SH-4), all supplied by
the caller. No allocation, texture pin, worker, or manager is created by this
codec. A prepared cache bakes the coordinates and no longer borrows that source.

Admitted section views borrow immutable bytes. Indexed access and decoding do
not repeatedly rescan CRCs; do not fabricate views or mutate their backing
storage. The semantic validator permits unused sources but validates them too.
Writers preflight all inputs before any output write. Decoder failures preserve
the destination. Output aliases with views or encoded bytes are rejected.

### Wire layout

All integer fields and binary32 bit patterns are little endian. There is no
native-struct serialization or trailing padding. Both CRCs use reflected
polynomial `0xedb88320`, initial accumulator `0xffffffff`, and final complement.

| Header offset | Bytes | Meaning |
| --- | --- | --- |
| 0 | 4 | ASCII `UVST` |
| 4 | 2 | Reserved, zero |
| 6 | 2 | Header size 40 |
| 8 | 4 | Exact total size |
| 12 | 4 | Nonzero source count S |
| 16 | 4 | Nonzero binding count B |
| 20 | 2 | Source stride 16 |
| 22 | 2 | Binding stride 8 |
| 24 | 2 | UV-pair stride 8 |
| 26 | 2 | Reserved, zero |
| 28 | 4 | Nonzero total UV-pair count U |
| 32 | 4 | CRC32 over bytes 40 through end |
| 36 | 4 | CRC32 over bytes 0 through 35 |

The exact size is `40 + 16*S + 8*B + 8*U`, representable in both uint32 and
`size_t`. Tables occur in that order immediately after the header.

Each 16-byte source entry contains four uint32 fields: model ordinal, first
global UV-pair index, nonzero pair count, and reserved zero. Source ranges must
be contiguous in table order, starting at zero and consuming exactly U pairs.
Overlaps, gaps and reordered payload ranges fail admission.

Each eight-byte binding contains a uint32 LAYR entry ordinal followed by a
uint32 UVST source ordinal. Bindings strictly increase by layer ordinal, with
no duplicates. Source ordinals must be in range. Several bindings may name the
same source.

Each eight-byte coordinate is binary32 U followed by binary32 V. NaNs and
infinities fail admission. Binary32 storage preserves the independent UV values
rather than forcing them through the model stream's signed fixed-point grid.

### Validation scope

`tests/pvr-chunk-uv-asset-test` covers an independent fixed-CRC golden, unaligned
input, every truncation and single-byte corruption, repaired-CRC malformed
fields, multiple/shared sources, lookup gaps, output preservation and aliases.
It also validates actual LAYR/model relationships, decodes coordinates, and
checks the real renderer's output UVs across reversed strips and shared IDs.

The scene suite checks both rejection by unsupported loaders and coherent
UV-aware publication/rollback, including metadata aliases and a decoder that
writes before failing. These numerical and admission tests are not texture
image, importer-conformance, presort, or physical-hardware proof.

## Material layers

LAYR associates an existing lightmap/emission layer with a contiguous range of
source strips in one model. A shared texture can have different roles, sampling,
UV transforms and tints in different draws. Texture identity is not material
identity. The codec, model-range admission, explicit CHNK scene loading and
texture residency preparation share the existing Chunk pipeline. Independent
UV storage, renderer/cache binding and explicit scene loading are implemented.
Auxiliary glTF import remains rejected until the host compiler preserves the
complete texture, UV and material meaning. Required meaning must not be silently
ignored by a generic loader.

### CHNK admission

Section type 16 (`PVR_CHUNK_ASSET_SECTION_MATERIAL_LAYERS`) carries LAYR and
must set descriptor flag bit 0 (`PVR_CHUNK_ASSET_SECTION_REQUIRED`). Encoding
this section with zero flags is malformed. Unknown flag bits are malformed;
unknown required section types are unsupported.

`pvr_chunk_asset_open()` is structural inspection, not rendering admission.
Custom loaders call `pvr_chunk_asset_requirements_check()` and acknowledge only
features they actually consume. Ordinary model/pair loading and ordinary scene
loading reject required layers with `ENOTSUP` before decoding model streams.
Section loading remains available for custom consumers and tools.

`pvr_chunk_scene_asset_load_layers()` is the explicit scene entry point. It
requires one directly readable LAYR section and loads the shared geometry
workspace. The host checks both checksums and every model and strip range.
Missing, duplicate or compressed layer metadata is rejected. Failure preserves
the layer output. There is no extra persistent
workspace, allocation or scene manager. The caller still chooses recipes and
pins auxiliary resources; accepting the layer-aware API promises to use them.

For independent coordinates, `pvr_chunk_scene_asset_load_layers_uv()` additionally
requires one raw UVST section. The converter verifies the associations.
The loader returns both borrowed views without expanding UV arrays. The LAYR-only loader still rejects required UVST. Coordinate selection,
decode and runtime binding remain explicit; see the [UVST loading contract](#independent-chunk-uv-source-sections).

### Load and preparation

1. Open immutable decoded bytes with `pvr_chunk_layer_section_open()`. The host
   verifies framing, CRCs, ordering, nonoverlapping ranges, reserved fields,
   finite affine UV rows, tint, sampler limits and texture-ID range.
2. Call `validate_models()` against the loader's ordered model-view array
   (MODL order for a multi-model asset, not polygon-section order). Referenced
   models are reopened once each; source strip bounds and unresolved execution
   requirements are checked before preparation.
3. For packaged textures, call `pvr_chunk_layer_section_validate_images()` on
   the LAYR and TEXS views before acquiring VRAM. It revalidates both sections
   and rejects missing auxiliary images. Packaged requirements are the union
   of direct-stream IDs (RSRC, when present) and LAYR layer IDs; RSRC usage bits
   and exact stream validation do not change. External textures need no TEXS.
4. Use `pvr_chunk_layer_section_validate_table()` for a fixed texture table, or
   `pvr_chunk_layer_section_prepare_residency()` to pin auxiliary identifiers
   through the existing adapter before starting a PVR list. Repeated identifiers
   reuse pins; on partial failure successful pins remain tracked for the normal
   binding release operation. RSRC still describes only direct stream usage.
5. Find a layer by model/source-strip ordinal, copy it to caller-owned
   preparation data and use `pvr_chunk_material_resolve_layer()`. That helper
   checks actual surfaces and recipe/profile admission.
6. Replay identical canonical geometry through the recipe. For the layer step
   use `pvr_chunk_material_layer_prepare_vertex()`, preserving clipping,
   coverage, depth, material order and resource lifetime through completion.

Source strips are numbered before filtering, clipping or topology expansion.
Ordinary prepared caches preserve that order. Do not use a frame-dependent
emitted-strip counter as the association key. Bounds validation is not itself
proof of support for a two-volume, modifier or compound render profile.

Views and source bytes remain immutable. Indexed decode takes constant work;
range lookup is logarithmic and does not repeat CRC scans. Model validation is
a load-time scan. Missing associations report `ENOENT` without changing output.
Outputs may not overlap source bytes or views. Serialization validates the
whole input, ordering, capacity and aliases before writing. Nothing allocates,
starts a worker, owns a scene or implicitly pins a resource. Existing model and
cache structures do not grow.

LAYR admits one textured lightmap **or** emission layer per source strip.
Standalone LAYR uses canonical draw UVs plus an affine transform; an explicit
UVST association can select independent coordinates instead. Selectors encoded
in LAYR's reserved byte and stacked layer combinations are rejected, not
approximated. Future changes
must be explicit; reserved bytes cannot silently change old content's meaning.
If conversion already baked a base-texture transform into canonical UVs, an
importer must derive the auxiliary mapping relative to those coordinates. It
cannot blindly copy an authored transform. Noninvertible mappings or different
UV sets need explicit attribute preservation, not a guessed inverse.

The host compiler's `pvr-uv-ir` module now centralizes base baking and proposes
relative transforms with an explicit independent-coordinate fallback. Shared
source-set identity and an invertible map are not sufficient proof of reusable
stored UVs: signed fixed-point or float rounding can destroy information before
the relative map runs. Check the actual decoded base corners against separately
baked auxiliary corners using the chosen error budget. LAYR and its
canonical-only admission are unchanged; the helper does not provide independent
UV serialization itself or make unsupported glTF layers importable. UVST now
provides that storage separately, with its own required-feature contract.

`pvr_uv_ir_select()` performs the decoded-corner comparison with a caller-chosen
absolute, per-component UV budget. It checks every supplied source reference,
preserves seam duplicates and rejects invalid late inputs even when an earlier
corner already ruled out reuse. Shared results carry the relative map;
independent results carry identity rows for coordinates baked once from the
authored auxiliary mapping. This avoids using base quantization loss as an
implicit layer approximation or applying a baked transform twice. The check
uses separate binary32 operations; target FP modes, clipping and image sampling
still need their own validation.

### Independent runtime coordinates

`dc/pvr_chunk_uv.h` now supplies a caller-owned runtime UV source for ordinary
Chunk strips. Query the model's strip/reference counts, supply one finite
`pvr_chunk_uv_t` per authored strip corner, and initialize a caller-owned strip
index. The index and UV array are borrowed, never allocated or attached to a
model automatically. On SH-4 the arrays cost eight bytes per corner and twelve
bytes per strip, plus the small source descriptor. Unused models pay no storage
cost and existing model/cache layouts are unchanged.

Coordinates follow source strip order and then original reference order, not
vertex-ID order. Repeated vertex IDs can therefore carry distinct UVs at seams.
The renderer applies the same first-two-reference swap as ordinary reversed
strips. Lookup is by source strip word offset, so skipping a strip does not
shift subsequent attributes. A selected strip's lookup is logarithmic; its
corner access is constant-time, with no per-frame full UV validation scan.

`pvr_chunk_model_emit_uv()` uses the existing filtered/clipped emitter, with an
optional prepared vertex plan. It selects UVs before the vertex policy callback
and before homogeneous clipping; generated near-plane vertices interpolate
these coordinates normally. `pvr_chunk_material_layer_prepare_vertex()` can
then apply the auxiliary affine/tint policy in that callback. Position, winding,
depth, colors and deformation are otherwise unchanged. The caller remains
responsible for replaying identical geometry across a material recipe.

`pvr_chunk_model_cache_build_uv()` bakes the selected coordinates into an
ordinary cache's existing packets before the build-time callback. Later cache
emission needs neither the UV source nor a new packet type. A separate prepared
cache for an auxiliary pass costs another cache allocation supplied by the
caller; this is not a claim that multiple cached UV sets are free. Use the
borrowed direct path when that tradeoff is undesirable. The implementation does
not mutate a base cache, duplicate an existing cache automatically, or install
a manager/thread.

Initialization checks the complete ordinary model, exact coordinate count,
finite coordinates, capacity and aliases before writing index/output. UV views,
indices, models and coordinate arrays must remain immutable during direct use.
Writable render/cache destinations may not overlap that borrowed storage.
Two-volume/modifier/cached-control stream families remain unsupported by this
ordinary UV source. These checks establish runtime binding, not LAYR admission.

LAYR still rejects independent selectors in its own UV-source byte.
The separate [UVST section](#independent-chunk-uv-source-sections) now stores per-reference
coordinates and explicit LAYR-entry associations, with required CHNK feature
gating and model/layer validation. The explicit UV-aware scene loader returns
both admitted views. Texture-manifest integration and auxiliary glTF import
remain separate work.

### Wire layout

All integers are unsigned little endian. UVs are IEEE binary32 bit patterns,
not native struct bytes. NaNs and infinities are invalid. Extra trailing bytes
fail. Both CRCs use reflected polynomial `0xedb88320`, initial accumulator
`0xffffffff` and final complement.

| Header offset | Bytes | Meaning |
| --- | --- | --- |
| 0 | 4 | ASCII `LAYR` |
| 4 | 2 | Reserved, zero |
| 6 | 2 | Header size 32 |
| 8 | 4 | Total encoded size |
| 12 | 4 | Nonzero entry count |
| 16 | 2 | Entry stride 64 |
| 18 | 2 | Reserved, zero |
| 20 | 4 | CRC32 over entry payload |
| 24 | 4 | Reserved, zero |
| 28 | 4 | CRC32 over header bytes 0–27 |

The exact size is `32 + count * 64`, representable in `size_t` and uint32.

| Entry offset | Bytes | Meaning |
| --- | --- | --- |
| 0 | 4 | Model ordinal |
| 4 | 4 | First source-strip ordinal |
| 8 | 4 | Nonzero strip count |
| 12 | 2 | Wire role: 1 lightmap, 2 emission |
| 14 | 2 | 13-bit Chunk texture identifier |
| 16 | 1 | Nearest/bilinear filter |
| 17 | 1 | Supersampling boolean |
| 18 | 1 | UV flip |
| 19 | 1 | UV clamp |
| 20 | 1 | Mip bias |
| 21 | 1 | UV source: zero (canonical) only |
| 22 | 2 | Reserved, zero |
| 24 | 4 | Unlit tint `0x00RRGGBB` |
| 28 | 24 | Six floats: two affine UV rows |
| 52 | 12 | Reserved, zero |

Wire role values are explicitly translated to runtime recipe roles. Entries
sort by model, then first strip. Same-model ranges cannot overlap. Inclusive
last-strip calculation cannot wrap, including at `UINT32_MAX`. Adjacent ranges
are allowed and need not be merged if material intent differs.

### Fixtures

`tests/pvr-chunk-layer-test` checks an independent 96-byte golden with fixed
CRCs, unaligned input, every truncation, every single-byte corruption,
CRC-repaired malformed fields, lookup gaps/boundaries, overflow, aliases,
unchanged outputs and concrete model ranges. The normal host-test runner
discovers it, and it has a `dreamcast` build target.

The layered material example serializes four procedural associations and uses
the decoded descriptors for recipe/vertex preparation. Its reference contexts
and expected UV/position/alpha checks remain independent. This is not an
imported glTF asset or a general scene loader. Presort/physical image gates
remain separate.

## Chunk model rendering

The immediate and prepared Chunk model emitters are bounded bridges between
admitted model streams and KOS PVR geometry sinks. They are deliberately
emitters, not a retained renderer: the application still owns the scene,
active list, materials, textures, model storage, animation state, preparation
memory, and workspace.

### Pipeline

One call performs these stages:

1. Preflight the complete polygon stream, matrix, workspace, sink, supported
   record families, state ranges, every referenced vertex, and total memory
   sink capacity.
2. Decode state records into `pvr_chunk_render_state_t`.
3. Resolve each indexed strip reference through the admitted model view.
4. Assemble one canonical or format-bound two-volume strip in caller-owned
   aligned workspace, correcting reversed-strip winding by exchanging the
   first two complete references.
5. Apply the explicit object-to-screen matrix through
   `pvr_geometry_project()` or `pvr_geometry_project_vertices()`. On Dreamcast
   this batch uses SH4ZAM while preserving the caller's XMTRX state.
6. Let the caller publish the strip's material, then emit the projected strip
   through the supplied memory, current-list, or explicit buffered-list sink.

No heap allocation, worker thread, hidden model index, or global render state
is introduced. The workspace only needs one vertex per entry in the largest
strip and can be reused as soon as the call returns.

The immediate functions scan bounded vertex records for every indexed
reference and require no preparation storage. Their `_prepared` counterparts
use `pvr_chunk_model_plan_t` to resolve the same references through a sparse
page table in constant time. Both forms preserve identical state, callback,
projection, sink, progress, and error behavior. Workspace and memory output
must not overlap either the prepared plan or its borrowed index entries.

The filtered immediate and prepared variants insert one caller-owned pass
predicate after state decoding and before vertex assembly. The predicate can
select an opaque, punch-through, or translucent pass without splitting or
reparsing the model stream. Rejected strips incur only bounded stream traversal
and do not invoke vertex or material callbacks or touch the sink. The existing
result structure retains its ABI and reports only emitted work; a filter that
needs rejection telemetry can count it in its caller-owned state.

### Material and texture boundary

Chunk texture records contain an asset identifier and sampling intent, not a
complete KOS texture surface. They do not specify a VRAM pointer, dimensions,
pixel format, mip layout, or ownership. Guessing those fields would make model
data control unrelated memory.

The `pvr_chunk_render_begin_strip_t` callback therefore receives the complete
decoded state immediately before each strip is emitted. For a PVR list sink,
the callback is required and normally performs these application-owned steps:

- resolve the outside and, when present, inside texture identifiers in an
  asset table;
- build or select the matching ordinary or two-volume polygon contexts;
- apply the decoded blend, filter, clamp, flip, mipmap, color, and strip policy;
- compile or select a checked `pvr_material_t` with
  `pvr_material_compile()` or `pvr_material_compile_two_volume()`; and
- submit the material to the same current or buffered list as the geometry.

Memory sinks may omit the callback because no polygon header is submitted.
They can also use it to capture state beside the emitted vertex array.

The material and residency adapters each provide immediate/prepared and
prepared-cache begin-strip forms. A cooked cache retains the decoded state,
source strip type, and source flags required for the same checked material
resolution, so cached emission does not need a parallel material system or a
second model-stream walk.

`pvr_chunk_render_state_list()` supplies the standard route: one/zero blending
without strip alpha is opaque, one/zero with strip alpha is punch-through, and
every other blend equation is translucent. The material and residency binding
filters apply exactly that rule to raw or prepared-cache strips. Their normal
begin-strip callbacks also reject a context compiled for the wrong list, so a
caller cannot silently submit a correctly decoded alpha material into an
incompatible active list. Applications render mixed authored opacity as three
explicit passes, each with a binding context compiled for its list.

The Chunk stream deliberately does not override the caller's texture
environment. A textured pass that expects material or vertex alpha to modulate
texture alpha should compile its base context with an alpha-modulating texture
environment; replacement and other environments remain valid explicit
application policy. The punch-through threshold is likewise global hardware
state and remains scene/pass ownership rather than model data.

### Default vertex policy

The emitter supplies deterministic defaults before
`pvr_chunk_render_prepare_vertex_t` runs:

- position comes from the indexed vertex record;
- UV0 comes from the strip reference when present, otherwise zero;
- strip ARGB overrides vertex diffuse ARGB, which overrides material diffuse,
  with opaque white as the final fallback;
- vertex specular ARGB overrides material specular, with zero as the fallback;
  and
- the last vertex in every strip receives `PVR_CMD_VERTEX_EOL`.

The prepare callback may replace every non-command vertex field. It receives
decoded normals, intensity values, metadata, user data, and bounded triangle
user words. A callback is required if any referenced vertex uses intensity
fields because combining those values with material and lighting state is
application policy rather than a universally correct packed-color conversion.
It is also required for a position W other than one because canonical
`pvr_vertex_t` carries only XYZ; the callback must resolve that extra component
into the submitted position. The emitter restores the command field after the
callback.

### Environment-map policy

`pvr_environment_map_uv()` converts one normalized view-space normal into the
standard KOS top-left-origin sphere-map coordinates. The allocation-free
`pvr_chunk_environment_map_binding_t` adapter makes that kernel directly
usable with the ordinary Chunk model emitter while preserving its two
callbacks and one opaque-data argument.

The adapter builds an inverse-transpose normal matrix from the caller's
object-to-view transform. On a strip carrying
`PVR_CHUNK_STRIP_ENVIRONMENT`, it prefers the per-reference strip normal over
the indexed vertex normal, transforms and normalizes it, and replaces UV0.
This precedence preserves authored hard-normal seams. It then invokes an
optional chained vertex callback, which may override the coordinates or add
lighting and other application policy. The required chained begin-strip
callback continues to own material resolution and header submission.

The generic UV kernel is also directly usable from two-volume and prepared
draw-cache callbacks. Those paths retain their distinct vertex layouts and do
not acquire hidden adapter state. Missing normals report `ENOTSUP`; malformed
normals and transforms report checked domain/range errors instead of silently
using the model's stored UV.

### Extended lighting policy

`pvr_lighting_apply_extended()` produces the two packed colors consumed by an
ordinary PVR vertex. Diffuse lighting, including negative-intensity dark
lights, is accumulated before saturation and multiplied by each sample's
diffuse material color. Positive lights can separately generate Blinn-Phong
RGB for `oargb`; the offset color's ignored alpha byte remains zero.

The optional distance cue linearly interpolates two caller-selected factors
over a world-space view-distance interval and multiplies only diffuse alpha.
It therefore composes with application blending and fog choices instead of
turning either one into model-owned state. Chunk immediate and draw-cache
callbacks can build samples from decoded or deformed position/normal data and
write the returned `argb` and `oargb` directly. The original minimal Lambert
function remains available when none of this policy is required.

`pvr_chunk_render_policy_binding_t` supplies standard immediate/prepared and
prepared-cache adapters for that work. Its three presets are deliberately
small:

- UNLIT preserves decoded colors and applies optional vertex intensities;
- DIFFUSE adds ambient plus signed directional or point Lambert lighting; and
- DIFFUSE_SPECULAR additionally generates positive-light offset color.

Environment-map UV generation and distance-cue alpha are orthogonal features.
The binding canonicalizes homogeneous positions, prefers per-reference normals
over indexed normals, maps compact exponent 0 through 16 to lighting powers 1
through 17, observes the strip ignore-light/ambient/specular flags, and then
runs an optional application callback. Its required begin-strip callback still
owns material/header submission. Matrices and lighting context are copied at
initialization; the admitted light array remains borrowed and immutable.

Cooked caches retain canonical UV/color results plus a per-reference base
normal, so hard-normal seams remain available to cached environment mapping and
lighting. A deformation resolver may replace that normal with a current-pose
normal before policy runs. Stream-specific custom vertex callbacks and bump
bases remain explicit application cached callbacks because their richer source
attribute vocabulary cannot be reconstructed from a cooked cache.

This is a rendering-policy adapter, not a second renderer. It adds no model
records or render-function markers, begins no scene or list, retains no model,
allocates nothing, and performs no work when not selected. Applications can
still pass their own callbacks directly to every emitter and cache path.

### UV encoding policy

The Chunk stream has three signed UV encodings with an explicit density and
range order. Signed UV10 is the default: it uses 6.10 fixed point for roughly
`[-32, 32)` with 1/1024 steps. Signed UV8 uses 8.8 fixed point for roughly
`[-128, 128)` with 1/256 steps when wider tiling is required. A finite
floating-point record is the escape path only when a coordinate lies outside
both fixed-point ranges. It is never selected merely to replace the normal
compact quantization policy.

The host converter selects that order automatically and never clamps an
out-of-range coordinate. A floating-point texture set occupies four 16-bit
words per vertex instead of two, which keeps the larger representation a rare
and measurable content choice. All three forms decode to canonical floating
U/V before clipping, cel-band subdivision, environment mapping, or prepared
cache construction, so later rendering policy does not branch on storage
format. Existing unsigned records keep their original meanings; the signed
and floating encodings have distinct record identifiers.

Topology-changing cel shading uses the same separation. The low-level
`pvr_toon_split_triangle()` primitive accepts an already evaluated scalar on
each canonical working vertex and partitions the triangle across any number of
ordered thresholds. The single-threshold case produces the exact sharp binary
boundary; additional thresholds use the same implementation. Signed UV8 and
signed UV10 records have already decoded to floating U/V before this stage, so
generated boundaries interpolate one canonical representation. The primitive
owns no material, light collection, model, cache, list, or scene.

`pvr_chunk_model_cache_emit_toon()` is the prepared hot path over that
primitive. It resolves the current deformation pose, batch-transforms normals
through the caller's inverse-transpose matrix, evaluates one scalar per strip
reference, restores triangle-strip winding, and subdivides at every crossed
threshold. The resulting independent triangles are color-modulated per band
and then pass through the existing SPLIT, DROP, or ASSUME_VISIBLE frustum
policy. Doing band subdivision before frustum clipping preserves generated UV,
base-color, and offset-color continuity through both topology-changing stages.

One threshold is the exact binary profile; multiple thresholds use the same
bounded implementation. An optional profile resolver can select different
thresholds and modulation ramps per cached material state. Flat-shaded strips
use one geometric face normal and therefore acquire no false internal
boundary. IGNORE_LIGHT strips remain unmodified. The cache, profile arrays,
strip scratch, maximum `2*N+1` band-triangle scratch, clip scratch, scene,
material header, and sink are all caller-owned. There is no per-frame
allocation, retained light manager, renderer marker in the model stream, or
mandatory cost for applications that do not call this policy.

`pvr_chunk_model_two_volume_cache_emit_toon()` applies the same geometric
policy to prepared two-volume surfaces without collapsing their paired
attributes. Band subdivision interpolates both UV pairs, both diffuse colors,
and both offset colors. Outside- and inside-volume colors have independent
optional modulation ramps. Intersecting geometry is clipped by two parallel
canonical attribute passes with identical positions, then recombined into the
original 32-byte color or 64-byte textured packet. The hardware therefore
continues to select the outside or inside parameter set per pixel after both
topology-changing stages. IGNORE_LIGHT preserves both authored sets unchanged.

For content that does not need topology-exact boundaries,
`pvr_toon_ramp_init()` admits a small borrowed lookup ramp once and
`pvr_toon_ramp_apply()` performs a logarithmic per-vertex lookup without
revalidating it. Base and offset colors have independent optional modulation
arrays, so a Chunk renderer can quantize diffuse bands and highlight bands
without allocating storage or changing the model grammar. This is explicitly
a throughput policy: endpoint colors may be interpolated across a primitive.
The prepared geometric emitters remain the exact choice when a threshold must
become a sharp line inside a triangle.

Prepared-cache wireframe drawing is another policy over the same canonical
geometry. `pvr_chunk_model_cache_emit_wire()` enumerates unique edges directly
from triangle-strip references instead of emitting all three edges of every
independent triangle. The full mesh mode therefore emits `2*N-3` edges for an
N-reference strip; boundary mode emits the N outside edges, and path mode emits
the `N-1` consecutive-reference edges.

Each centerline segment is clipped against the homogeneous screen/W frustum
before it becomes a four-vertex screen-space quad. This preserves a constant
pixel width and prevents a near-plane endpoint from reaching projection. A
profile may preserve prepared/per-frame endpoint colors or replace them with a
constant base and offset color. The model contains no wireframe marker, and the
cache, resolved-strip workspace, profile, material header, list, and scene all
remain caller-owned.

Silhouette outlines use a separate inverted-shell pass rather than changing
the Chunk model grammar. `pvr_toon_outline_expand()` provides checked normal
extrusion, using SH4ZAM vector math on Dreamcast, while
`pvr_chunk_model_cache_emit_outline()` composes that operation with prepared
deformation, smooth or flat-shaded normal policy, frustum clipping, and the
existing geometry sinks. Applications draw this shell before the ordinary
surface and submit an untextured material with the opposite culling mode.
Object-space width, colors, scratch, material, scene, and list remain explicit.

The dedicated two-volume path follows the same position and callback policy.
Ordinary texture and material records update the outside-volume fields;
two-volume variants update `secondary_*`, the inside-volume fields. Textured
two-volume strips carry independent UV0 and UV1. Vertex packed colors override
the corresponding material color in both parameter sets; otherwise each set
uses its own material diffuse/specular value, then opaque white/zero. The
untextured 32-byte layout has two diffuse colors and no offset-color fields.

### Preflight and failure

Built-in validation finishes before the first callback or sink write. A memory
sink also reserves capacity for the complete model up front, so `ENOSPC` cannot
leave a partial model there. Reserved state bits and invalid exponents report
`EILSEQ`; arithmetic overflow reports `ERANGE`.

Callbacks, projection, and non-memory sink publication can still fail after a
prior strip was emitted. `pvr_chunk_render_result_t` and the sink's emitted
counter then describe the complete valid prefix. A callback returning a
negative value should set errno; the emitter uses `EIO` if it did not.

The ordinary Chunk model path intentionally fails with `ENOTSUP` during
preflight for record families that need a different material or topology
contract:

- modifier-volume geometry;
- two-volume texture, material, and strip records;
- cached-polygon control records.

These records are not skipped or approximated. Deferred polygon capture/draw
controls are classified by `pvr_chunk_model_info_t` as requiring polygon
canonicalization; they describe cross-hierarchy execution ordering rather than
a reusable submesh inside one Chunk model. Importers must evaluate their
complete deformation dependency and emit ordinary strips. KOS deliberately
does not create a second runtime polygon cache beside prepared draw caches.

Two-volume texture, material,
and strip records instead use `pvr_chunk_model_emit_two_volume()`, which binds
the entire call to either KOS's complete 32-byte untextured layout or 64-byte
textured layout and rejects mixed layouts before output. Modifier geometry,
and cached-polygon controls remain explicit unsupported boundaries in both
polygon emitters.

An ordinary bump-material record updates a persistent signed-normalized
direction/up basis in `pvr_chunk_render_state_t`. The ordinary emitter requires
a prepare callback for every later strip while that basis is active. That
callback combines the basis with application-owned light direction and bump
strength, then writes the PVR packed bump value to the vertex offset color.
The renderer does not guess either missing input. Two-volume emission rejects
bump material because the compact format defines no corresponding inside
parameter record.

### Frustum policy

`pvr_chunk_model_emit_clipped()` and its prepared-plan variant make clipping a
per-call choice for ordinary Chunk strips. Both first classify the retained
model sphere. An outside model returns before touching either stream, while an
inside model stays on the ordinary strip emitter. An intersecting model is
expanded into independent winding-correct triangles under one of three
policies:

- `PVR_CHUNK_CLIP_SPLIT` clips against all six homogeneous planes and linearly
  interpolates UV, base color, and offset color at generated edges;
- `PVR_CHUNK_CLIP_DROP` emits only triangles already wholly inside every plane;
- `PVR_CHUNK_CLIP_ASSUME_VISIBLE` skips classification and clipping when the
  caller has stronger scene-level knowledge.

The split workspace holds the bounded output of one source triangle; it is not
a model-sized intermediate buffer. Memory sinks are preflighted against the
worst-case expansion before callbacks or output, so insufficient capacity is
failure-atomic. The retained sphere must enclose any callback-driven
deformation used to make the model-level rejection safe.

Two-volume vertices carry more interpolants than canonical one-volume packets,
so that path remains separate rather than silently discarding its extra state
through the ordinary clipper. Closed modifier volumes use the dedicated
near-plane warp described below.

### Modifier-volume topology

`pvr_chunk_model_emit_modifiers()` is a separate pass over the same admitted
model view. It consumes only modifier-volume records and therefore composes
with either polygon emitter without duplicating model storage. Triangle records
emit directly. Quads split into `(0,1,2)` and `(2,1,3)`. Strip expansion swaps
the first two indices on alternating triangles, and also applies the record's
reversal flag, so independent modifier packets preserve strip winding.

Each nonempty volume record is one logical modifier volume. Every triangle but
the last receives `PVR_MODIFIER_OTHER_POLY`; the last receives the caller's
validated include or exclude mode. List, culling, and final-mode policy are
explicit in `pvr_chunk_modifier_config_t` because the Chunk topology record
does not own PVR list policy. For current or buffered output, each checked
32-byte header and 64-byte triangle is published as one 96-byte operation.
Memory sinks receive only projected `pvr_modifier_vol_t` packets.

The optional callback receives decoded source vertices and bounded per-triangle
user words. It can apply an application-specific position-W policy or fill
dummy fields before all three positions are projected through the format-aware
SH4ZAM geometry path. Complete triangle count, memory capacity, configuration,
and overlap validation occur before callbacks or output.

`pvr_chunk_model_emit_modifiers_warped()` and its prepared-plan variant solve
the modifier near-plane case without cutting open the source volume. They use
the transform and near-W bound in a caller-owned `pvr_frustum_t`; every point
nearer than that bound is projected on the bound instead. Shared source points
therefore remain shared, the triangle count and include-last sequence do not
change, and the volume cannot acquire a clipping hole. Side and far clipping
remain normal PVR policy. The unwarped entry points remain the lowest-overhead
choice when scene-level bounds prove the volume does not cross the near plane.

### Concurrency and lifetime

The model view and both source streams must remain immutable for the complete
call. Workspace may not overlap either stream, the transform matrix, or a
memory sink; a memory sink must also remain separate from the streams and
matrix. Callbacks execute synchronously on the caller's thread. They may use
application asset tables, but must not mutate the active model, workspace, or
sink. The emitter retains no pointer after return.

### Chunk model closure and extension boundary

The Chunk runtime and its core host compiler are closed at the API and
emulator-validation level. No required model-format, deformation, rendering,
animation, hierarchy, or cell-sprite feature remains from this audit. Further
work belongs to one of two explicit categories: physical-hardware validation,
or demand-driven expansion of the host content pipeline.

The admitted host scene vocabulary already covers multi-model hierarchy and
instancing, general skinning, sparse morphs, transform and instance-specific
morph animation, colored vertices, per-reference UV and normal seams, triangle
strips and fans, selected texture-coordinate sets, base-color texture
transforms, material opacity, exact signed-scale fallback transforms, and
resolved parent-result deformation. It canonicalizes these features into one
target representation and round-trips every emitted asset before publication.
Additional interchange-format extensions are content-tool work, not missing
target runtime capability and not a graphics-closure blocker.

The flat parent-before-child hierarchy, complete-pose deformation, explicit
XYZ/ZXY Euler or quaternion sampling, and cubic Hermite tangents remain the
established contract. The separate cell-sprite pipeline remains outside the 3D
mesh grammar; its storage, timestamped streams, events, motion binding,
priority, materials, colors, and compact or colored 2D/3D output are complete.
Neither subsystem should acquire pointer-tree execution, deferred polygon
processing, or hidden scene ownership in a future extension.

Closure includes distinct signed UV8/UV10
records with automatic host-side selection and a finite float-UV escape for
coordinates outside both compact ranges, the backward-compatible CHNK checked
section directory and generic section loader, the canonical host scene IR and
pointer-free checked hierarchy section/binder, variable-count skin influences
beside the four-weight fast path, the pointer-free checked general-skin
section/parser/materializer, shape-to-morph binding, the pointer-free checked
sparse morph section/parser/materializer, the pointer-free checked animation
section/parser/materializer, the pointer-free checked morph-weight animation
section/parser/materializer and scene cross-validation,
volume iteration/collision reuse, the pointer-free
checked texture-resource manifest with exact model/table admission and
residency preparation, retained bounds and clipping, environment-map UV
generation, signed diffuse/specular lighting, Catmull-Rom tracks, hierarchy
traversal, ordinary/two-volume/modifier prepared caches, prepared-cache
inverted-shell outlines, and strip-topology wireframe drawing.

CHNK cooked-cache sections are also complete. `CACH` encodes ordinary,
two-volume, or modifier prepared geometry without host pointers or host-sized
fields. Every section has canonical offsets, fixed-width descriptors, separate
payload/header CRCs, finite packet and deformation checks, and exact topology
validation. Loading materializes the section into the existing caller-owned
cache objects, so all established emitters, filters, deformation resolvers,
toon, outline, and wireframe policies remain the only runtime paths. Texture
identifiers remain stable asset references and are rebound through the
existing material callbacks rather than baking VRAM addresses. The host
converter emits and round-trip validates the ordinary cooked section when
`--cooked-cache` is selected; the public serializer supports all three cache
families for specialized content pipelines. Omitting the option keeps the
portable source streams without paying the cooked-cache storage cost.

The signed encodings use distinct record types, so existing unsigned streams
remain unambiguous without adding a version field to the borrowed raw-model
descriptor. Container versioning, optional bundled sections, and stream-record
semantics remain separate contracts.

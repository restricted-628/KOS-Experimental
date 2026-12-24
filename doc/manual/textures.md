# Textures and VRAM

[Manual](../README.md) · [Previous · Video and the PVR driver](video.md) · [Next · Sprites, tilemaps and particles](sprites.md)

Start with the final surface layout. The bytes on disc, the VRAM allocation and the texture address stored in a polygon header need not be identical.

## From host file to renderable surface

1. Cook the image with [libVQ](../../addons/libVQ/README.md) or [pvrtex](../../utils/pvrtex). Record the format, dimensions, palette bank, mip chain and codebook size.
2. Initialize a [surface](../../kernel/arch/dreamcast/include/dc/pvr/pvr_txr.h) or inspect a [texture archive](../../addons/include/dc/pvr_texture_archive.h) entry. Use the destination layout's `byte_size` for ordinary uploads and the full `entry.dma_bytes` for direct disc reads. Use a [managed heap](../../kernel/arch/dreamcast/include/dc/pvr/pvr_texture_heap.h) for movable allocations or a fixed reservation for predictable placement.
3. Upload once. Publish a cache entry only after a successful upload. Keep indexed palettes valid for all draws sharing those entries.
4. Bind the resolved surface, pin it for outstanding draws and wait for the last [render ticket](video.md) before eviction. When using a compact codebook, free the original allocation address.

## Choose indexed VQ mipmap residency

| Path | Storage and behavior | Limit |
| --- | --- | --- |
| `pvr_chunk_texture_image_surface_init()` | Expand once on CPU into a twiddled index chain | Flycast fallback. Check the smallest PAL4 mip levels visually. |
| `pvr_chunk_texture_image_surface_init_native()` | Retain the packed codebook and indices in VRAM | Experimental. Physical sampling offsets still need verification. |

For external writes to a movable texture, reserve an unpublished slot with
`pvr_texture_heap_begin_write`. Its physical address and capacity bound the
entire DMA span, including any padding. Keep the token until the request
and callback retire. Commit after an exact successful transfer, otherwise abort. Never use
the write pointer for sampling. See [fiber-vram](../../examples/dreamcast/cdrom/fiber-vram)
and the [libPVR bank adapter](../../addons/libPVR/README.md#movable-bank-textures).

For staged palettized VQ mip chains use `PVR_TXR_TRANSFER_CPU`, keep layout-specific caches and check `ENOTSUP` before assuming an async upload was queued. Compare [compact VQ](../../examples/dreamcast/pvr/vq_compact), [texture residency](../../examples/dreamcast/pvr/texture_residency) and [surface layout](../../examples/dreamcast/pvr/texture_surface).

## Detailed reference

- [PVM texture archives](#pvm-texture-archives)
- [Contiguous PVR memory reservations](#contiguous-pvr-memory-reservations)
- [Fixed-slot texture residency](#fixed-slot-texture-residency)
- [Compact VQ codebooks](#compact-vq-codebooks)
- [Per-texture palettes through VQ](#per-texture-palettes-through-vq)

## PVM texture archives

Use a standalone archive for sprites, UI or shared textures. It needs no
model. The same bytes work as an AFS member or a file. For example, from the
repository root with the host tools built, run

```sh
utils/pvrtex/pvrtex-libvq -i wall.png -o wall.dt -f rgb565 -c 64
utils/pvrtex/pvrtex-libvq -i icons.png -o icons.dt -f pal4bpp
python3 utils/pvrtex/pvm.py level.pvm 7=wall.dt 19:4=icons.dt
addons/libkosdec/libAFS/.build/host/afs pack game.afs level.pvm
```

Use a new output path. Each argument gives a unique ID (0–8191), an optional
palette bank and a DcTx file from either pvrtex frontend. Direct-color PVR
files with optional GBIX are also accepted. The packer preserves the global
index independently of the game ID. Indexed images need
a bank and the matching `.dt.pal` file. PAL4 banks 0–63 and PAL8 banks 0–3
share 1024 entries. Choose disjoint ranges for different simultaneous palettes.
The packer preserves encoded bytes including compact VQ indices. Partial
textures and compressed stride are unsupported.

PAL4 and PAL8 VQ mip chains stay compressed in PVM and AFS. Choose the
residency layout when initializing the surface prototype.

- `pvr_chunk_texture_image_surface_init` keeps the Flycast fallback. It expands
  each chain once on upload into twiddled palette indices. In Flycast the
  PAL4 2×2 and 1×1 levels differed from the reference despite correct VRAM
  readback.
- `pvr_chunk_texture_image_surface_init_native` keeps the packed codebook and
  indices in VRAM. This path is experimental. Hardware sampling offsets still
  need verification and Flycast expects different offsets.

For both paths size VRAM from the prototype's `byte_size`, use separate caches
for different layouts and upload staged chains with `PVR_TXR_TRANSFER_CPU`.
Staged chains require padding or expansion. For direct disc DMA the packer
prepares the final native fetch word on the host.

### Load by ID

Include `<dc/pvr_texture_archive.h>`. For AFS, also include `<kosdec/afs.h>`
and link libAFS. For fixed archives, [generate an index](../../addons/libkosdec/libAFS/README.md)
and call `kosdec_afs_open_indexed` with its matching archive. Get a member
by ordinal or name. The reader below keeps every position relative to the
selected member.

```c
static ptrdiff_t read_member(void *ctx, uint64_t pos, void *dst, size_t n) {
    struct kosdec_afs_member *member = ctx;
    size_t used;
    if(pos > member->bytes ||
       kosdec_afs_read(member, pos, dst, n, &used) != KOSDEC_AFS_OK)
        return -1;
    return used;
}
```

1. Call `pvr_txr_archive_open(&archive, read_member, &member, member.bytes,
   directory, capacity, &needed)`. Passing NULL and zero for the workspace
   returns ENOSPC and the size needed. A standalone file uses a seek/read
   callback and its exact size. Keep the source and directory immutable.
2. Use `pvr_txr_archive_find` for metadata or `pvr_txr_archive_get` to enumerate.
   On a cache miss, `pvr_txr_archive_read(&archive, 7, staging, bytes, &entry)`
   reads one image synchronously. Use `entry.image.data_size`
   from the metadata to size staging.
3. Initialize a surface prototype with `pvr_chunk_texture_image_surface_init`.
   Use separate [residency caches](#fixed-slot-texture-residency) for different
   layouts and distinct cache keys across archives. Reserve a matching slot.
   For indexed images, select ARGB8888, retire previous users of the bank,
   apply the palette with `pvr_txr_archive_apply_palette` and bind `entry.bank`.
4. When staging and image lengths are 32-byte aligned and no padding or
   expansion is needed, use `pvr_txr_archive_upload_async`. Otherwise use
   `pvr_chunk_texture_image_upload` with `PVR_TXR_TRANSFER_CPU`. For async
   uploads, keep staging and the destination alive until terminal completion,
   including after a timeout. Destroy the completed request.
   Publish the slot on success. Abort a reservation on submission failure or
   terminal failure. Unpin after the last render using it retires.

The [Chunk converter](chunk.md#embedded-pvm-textures) also accepts
`--pvm FILE`. Use `pvr_txr_archive_open_chunk()` on the containing model.

### Direct PVM reads from disc to VRAM

Use this path for frequently loaded native images. It spends disc space on
sector alignment to avoid a RAM copy. For many small textures the compact
indexed layout and staged reads may be a better fit.

```sh
python3 utils/pvrtex/pvm.py --direct level.pvm 7=wall.dt 19:4=icons.dt
python3 utils/pvrtex/pvm.py --direct --verify level.pvm 7=wall.dt 19:4=icons.dt
python3 utils/pvrtex/pvm.py --index original.pvm --direct converted.pvm
```

`--index` imports a plain PVM, preserving model order, names, global indices
and physical IDs. It accepts the supported direct-color PVRT layouts and
non-mipmapped PAL4/PAL8 images with distinct bank palettes starting at color
zero. Supply metadata before the images. The host converts 16-bit palettes to
ARGB8888. Omit `--direct` for a compact indexed copy. Keep the original when
an external reader needs a plain PVM.

Include [dc/pvr_texture_archive_iso.h](../../addons/include/dc/pvr_texture_archive_iso.h).
Open the directory as above. Once open, binary search by ID uses no disc I/O.

1. Call `pvr_txr_archive_find` and use `entry.dma_bytes`. Zero means the
   image requires the staged path. The sector span can exceed the native
   surface's `byte_size`. Reserve the whole span for this image alone.
2. Create a native surface from the entry's metadata. Bind a 32-byte-aligned
   allocation with `pvr_txr_surface_bind` or `pvr_txr_surface_bind_vq`. Use
   the stored codebook start for VQ. Leave the surface unpublished.
3. Call `pvr_txr_archive_read_vram(&archive, id, fd, base, &surface)` with a
   dedicated direct ISO9660 descriptor. Use zero for a standalone file or
   the sector-aligned byte offset of an uncompressed AFS member. Success
   means an exact transfer. No CPU texture readback or hash pass follows.
4. For async I/O call `pvr_txr_archive_read_vram_async` with a timeout in
   milliseconds. It returns a disc request. Serialize use of that descriptor
   and keep the destination reserved through request and callback retirement.
   Check completion and all byte counts against `entry.dma_bytes`. Destroy
   the request successfully before publication or reuse, including after
   cancellation or timeout. Apply palettes and manage draw pins separately.

The [direct probe](../../tests/pvr-chunk-texture-asset-test/archive-direct.c)
shows both paths. A compressed container still needs the decoder below.

### Streaming a compressed archive to VRAM

Wrap the finished PVM archive with the [KLZS packer](../../addons/libLZ4/README.md#seekable-assets).
Keep the original PVM when the extra compression saves too little space.
The same range API works with a packed file or a sector-aligned AFS member.

```sh
make -C utils/lz4pack
utils/lz4pack/lz4pack level.pvm level.kls
```

Link `-lLZ4` and include `<kos/lz4_seek_iso.h>`. Open a dedicated
ISO file description with the game's running block decoder. Use
`lz4_seek_iso_open_packed` for immutable output from the packer. The ordinary
open has the same contract. Only the host checks hashes.
Use `lz4_seek_iso_read_at` as the PVM reader, the stream as context and
`lz4_seek_iso_size(stream)` as the decoded length. Opening the directory
is synchronous and reuses the stream's arena. It reads the blocks covering
the directory. Keep that directory and the stream alive during use.

1. Call `pvr_txr_archive_range(&archive, id, &offset, &bytes)`. Check the
   staging capacity before `lz4_seek_iso_start(stream, offset, staging, bytes)`.
2. Pump `lz4_seek_iso_poll(stream)`. On cancellation or error drain the
   range through its terminal result and discard the bytes. On success,
   `pvr_txr_archive_finish(&archive, id, staging, bytes, &entry)` publishes
   the image without another read.
3. Submit the checked entry with `pvr_txr_archive_upload_async` when the
   layout permits. A second range may start in separate RAM during upload.
   Observe the upload retirement and residency rules above. Keep each
   staging buffer immutable until its own DMA retires.

The [disc probe](../../tests/lz4-seek-test/texture.c) compares two uploads
with VRAM readback. Encode two 256×256 images with `pvrtex-libvq -f rgb565`
using the default twiddled layout, pack IDs 7 and 8 with `pvm.py`, then
wrap the result as `level.kls`. Place this file in the disc root. Compile
the probe with `kos-cc` and link with `-lLZ4`. Its two staging buffers and
readback buffer belong to the probe. A game can reuse one staging buffer
by waiting for upload retirement before starting another range.

### Layout and checks

PVMH describes the model list. `pvr_txr_archive_info` exposes the stored
name, category, status, global index and physical ID by model-list ordinal.
A plain PVM maps IDs to physical PVRT order. Opening scans chunk headers and
keeps the directory and palette data in the caller's workspace. The reader
accepts square, rectangular, VQ, small VQ and indexed images. For mip records
that omit four leading bytes, use `pvr_txr_archive_read` to restore the padding.

The packer adds an optional `KOSX` chunk after PVMH. It points directly to the
PVRT image bytes and PVPL colors. There is one copy of each payload. This
allows sparse game IDs, 32-byte aligned image starts, exact codebook lengths
and direct range reads. Category `0x80` requires the extension for layouts
such as palettized VQ, arbitrary codebook sizes and stride. Use `--standard`
for dense IDs starting at zero and layouts representable without KOSX.
A reader that skips unknown chunks can still extract standard images.
External engines cannot be assumed to sample private layouts.

The packer checks image layouts and verifies the written archive against
the generated bytes on the PC. Repeat with `--verify` and the original inputs.
KOSX stores the first PVRT offset and total archive length. Each sorted
32-byte row includes the image offset, logical size and optional DMA span at
byte offsets 12, 16 and 20. Direct payloads begin on 2,048-byte boundaries.
Each transfer ends before the next PVRT header. The format reserves a
separate sector between transfers for alignment and the next header.
Regenerate older KOSX files and rebuild consumers. Plain PVMs still open
by scanning chunk headers. A `.chk` file may contain an embedded `TEXS`
section. Standalone texture archives use `.pvm`.

Run `gmake -C tests/pvr-chunk-texture-asset-test test-archive` for the host
round trip. With the Dreamcast environment active and KOS rebuilt, the
`archive-dreamcast` target builds `.build/archive-test.elf` for staged uploads
and `.build/archive-direct.elf` for direct DMA. Boot the latter with
`.build/direct.pvm` and `.build/test.afs` at the disc root. It checks
standalone and AFS transfers without reading VRAM back.

## Contiguous PVR memory reservations

The reservation layer keeps the established PVR memory allocator as the only
owner of dynamically allocated VRAM. One `pvr_mem_reservation_t` represents one
32-byte-aligned `pvr_mem_malloc()` allocation and can expose checked slices
without maintaining a hidden suballocator or global resource registry.

### Surface planning

Applications first initialize each `pvr_txr_surface_t` without allocating it.
`pvr_txr_surface_plan_reservation()` validates every descriptor and calculates
aligned, non-overlapping offsets plus the exact total reservation size. It uses
two passes so malformed metadata, arithmetic overflow, output aliasing, an
already-bound surface, or a plan larger than physical PVR RAM leaves every
output unchanged.

After allocating the total size, `pvr_txr_surface_bind_reservation()` binds one
surface to its exact encoded byte range. Each resulting surface remains an
ordinary checked KOS surface and works with existing upload, asynchronous
transfer, readback, material, and render-target operations.

### Ownership

The reservation owns the VRAM allocation. Bound surfaces are non-owning views;
they do not free or extend into neighboring slices. Applications must clear all
borrowed surface descriptors with `pvr_txr_surface_release()` before releasing
the reservation. The API neither tracks renderer use nor moves allocations, so
the existing rule still applies: do not release or rewrite a range while the
PVR is sampling or rendering to it.

Only reservation allocation consumes resources. Planning, slice resolution,
surface binding, and release create no thread, worker, queue, callback, or
permanent workspace.

## Fixed-slot texture residency

`pvr_txr_residency_t` provides an opt-in policy layer for applications whose
complete texture set is larger than the VRAM they choose to reserve. It keeps
one homogeneous set of checked texture surfaces in a contiguous VRAM
reservation and maps application-defined 32-bit identifiers onto those slots.

The cache does not replace the PVR allocator or texture transfer APIs. It adds
only bounded residency state:

- slot and surface arrays are supplied in main RAM by the caller;
- initialization performs one contiguous `pvr_mem_malloc()` allocation;
- every slot has the exact layout of one unbound surface prototype;
- lookups, reservation, publication, pinning, and eviction allocate nothing;
- no thread, transfer queue, decompressor, source buffer, or periodic task is
  created; and
- all public operations require external serialization in ordinary thread
  context.

This makes the facility pay-for-use and leaves asset storage, compression,
prefetch prediction, and frame policy with the application.

### Loading contract

A miss is handled in two phases:

1. `pvr_txr_residency_reserve()` selects an empty slot or the oldest ready
   unpinned slot. The returned slot enters `PVR_TXR_RESIDENCY_LOADING` with one
   caller-owned pin.
2. The caller fills the standard `pvr_txr_surface_t` using a synchronous or
   asynchronous checked upload. After the transfer is terminal, it calls
   `pvr_txr_residency_publish()` on success or
   `pvr_txr_residency_abort()` on failure or cancellation.

Publication retains the original pin. The application can therefore compile a
material and submit geometry immediately without a gap in which another cache
operation could evict the newly loaded texture.

A loading identifier is not visible as ready: acquisition reports `EAGAIN`.
An aborted partial upload becomes empty and cannot be sampled. The associated
asynchronous request must be terminal before either publish or abort, because
the residency layer deliberately does not own request lifetime.

### Sampling and eviction safety

`pvr_txr_residency_acquire()` returns a generation-checked handle and increments
the slot pin count. `pvr_txr_residency_unpin()` must not run until every render
which may sample the surface has completed. A render ticket or the established
PVR completion wait can provide that boundary.

Pinned and loading slots are never eviction candidates. If every slot is in
one of those states, reservation reports `EBUSY`. Reusing an old handle after
its slot has been replaced reports `ESTALE`, preventing it from unpinning a
different texture which later occupied the same VRAM.

Recent use is recorded on successful acquisition and publication. Empty slots
are selected by index before eviction begins; full caches choose the ready,
unpinned slot with the oldest stamp. Cumulative hit, miss, eviction, loading,
and pin counts are available through `pvr_txr_residency_get_status()`.

### Integration

Every resident slot is an ordinary checked surface. While its handle remains
pinned it can be used with normal polygon contexts, Chunk model texture
binding tables, compact VQ sampling addresses, synchronous transfers, or the
existing interrupt-driven asynchronous DMA requests.

A CHNK `TEXS` image can initialize the same surface description with
`pvr_chunk_texture_image_surface_init()`. Homogeneous image sets can use that
descriptor as the residency prototype, then reserve, upload the admitted image
bytes, and publish through the existing two-phase contract. Mixed dimensions
or formats remain separate caches or individually allocated surfaces; the
serialized asset does not weaken the cache's fixed-layout guarantee.

The cache uses identical slot layouts intentionally. Fixed-size slices avoid
runtime VRAM fragmentation and make replacement deterministic. Applications
which need mixed texture sizes can create several residency caches for size or
format classes, or continue using individual surfaces and general contiguous
reservations.

## Compact VQ codebooks

The PVR texture format reserves a 2,048-byte address window for 256 VQ
codebook entries before the index data. A texture does not need to store all
256 entries when its indices use only a smaller contiguous range at the high
end of that table.

KOS represents this layout with a normal `pvr_txr_surface_t` initialized by
`pvr_txr_surface_init_vq()`, `pvr_txr_surface_alloc_vq()`, or
`pvr_txr_surface_bind_vq()`. For `N` stored entries:

- the physical codebook size is `N * 8` bytes;
- the first legal index is `256 - N`;
- stored index data follows the compact codebook immediately; and
- the texture-header address is the storage address minus `2048 - N * 8`.

For example, a nonmipmapped 64x64 VQ texture with 16 entries stores 128 bytes
of codebook and 1,024 bytes of indices. Its encoded storage is therefore 1,152
bytes instead of the 3,072 bytes occupied by the full codebook. Its indices
must be 240 through 255, and its texture-header address is 1,920 bytes before
the stored codebook.

### Two addresses, two roles

`surface.vram` always identifies the first byte physically owned by the
surface: the stored compact codebook. Allocation, upload, readback,
reservation bounds, and release all use this storage address.

`pvr_txr_surface_get_texture_address()` returns the address encoded in a
polygon or sprite texture header. It is earlier for compact VQ because the PVR
still locates index data at a fixed 2,048-byte displacement. The omitted low
codebook slots may overlap preceding VRAM content because correctly biased
indices never select them.

The checked constructors reject a compact binding whose adjusted texture
address would fall outside PVR RAM. A caller packing textures manually should
therefore validate the complete binding rather than calculating the adjusted
address itself.

### Encoding and transfer

`pvr_txr_surface_get_vq_index_base()` reports the required index bias. Content
tools should add this value to every local codebook index and write only the
selected high-entry range.

For generated textures, the optional [libVQ Dreamcast encoder](../../addons/libVQ/README.md#dreamcast-encoder)
returns the book and indices in main RAM. Pass `texture.codebook_bytes / 8`
as the entry count to `pvr_txr_surface_alloc_vq()`. A padded book always
uses 256 physical entries even if the encoder trained fewer. Upload
`texture.data` for `texture.bytes` using `pvr_txr_surface_upload()` and
`PVR_TXR_TRANSFER_CPU`. Once the synchronous upload returns, release the
main RAM payload with `vq_texture_free()`. Retain the surface through the
last draw.

The stored representation is contiguous, so ordinary surface uploads and
readback work unchanged. A complete DMA upload additionally requires the
source, destination, and byte count to satisfy the existing 32-byte transfer
contract. Some codebook entry counts make the index-data boundary unsuitable
for an independent DMA range even though a complete transfer is aligned; CPU
range transfers remain available for those segments.

Compact surfaces can be placed in a contiguous texture reservation and used
through Chunk model texture bindings. The reservation owns only stored
bytes, while material resolution automatically selects the adjusted sampling
address.

Compact codebooks are independent from the
[per-texture VQ palette layout](#per-texture-palettes-through-vq). The palette layout retains
all 256 entries and repurposes them as independent 16-bit colors; compact VQ
reduces the number of entries physically stored.

## Per-texture palettes through VQ

The PVR's VQ codebook can represent a private 256-color palette for one
texture. Each VQ entry contains four 16-bit texels. Repeating one color across
all four positions makes the entry behave as a single indexed color when the
hardware texture is declared at twice the logical width and height.

For a logical `W` by `H` byte index image:

- initialize an ordinary VQ surface at `2W` by `2H`;
- build its full 2048-byte codebook with `pvr_txr_vq_palette_build()`;
- store the `W * H` indices in the ordinary twiddled VQ index order; and
- compile the texture header with the surface's doubled dimensions.

A logical 256x256 texture therefore uses a 512x512 VQ surface containing a
2048-byte private palette and 65536 index bytes. The equivalent ordinary
16-bit 256x256 texture occupies 131072 bytes. Global palette-bank state is not
used, although each private color has the selected surface format's 16-bit
precision rather than the wider global palette modes.

This layout uses all 256 hardware codebook entries. It is separate from compact
codebook storage, which changes the physical codebook size and requires biased
VQ indices and a correspondingly adjusted texture address. See the
[compact VQ codebook guide](#compact-vq-codebooks) for that layout.

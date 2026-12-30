# libLZ4

[Copy the compressed VMU save example](../../examples/dreamcast/drop-in/save-payload/main.c) · [Build and run](../../examples/dreamcast/drop-in/README.md)

KallistiOS builds LZ4 as the optional static archive
`addons/lib/dreamcast/libLZ4.a`. From the KOS root, initialize the pinned source
before building the addon or its host tools:

```sh
git submodule update --init addons/libLZ4/upstream
```

`upstream/` points to [lz4/lz4](https://github.com/lz4/lz4) at v1.12.0
(`36f36d0f3e59668936da3d2b3a48e85cd1613062`). The addon and host tools compile
the same files under `upstream/lib`. The public LZ4 block, high-compression,
Frame and xxHash header paths in `addons/include` link to the pinned headers.

`<kos/pvr_chunk_asset_lz4.h>` supplies the optional LZ4 Frame decoder callback
for Chunk files. It accepts one exact frame, checks its
declared content size and dictionary ID and rejects trailing bytes. Keep
the borrowed input, dictionary and previous output stable through completion.
The host uses upstream Frame validation and checks the decoded section CRC.
SH-4 reads only the frame parameters and block lengths needed for bounded
decoding. It uses `LZ4_decompress_safe_usingDict` and skips checksum fields.
The generic upstream Frame and VMU save interfaces keep their own checks.

Use `pvr_chunk_asset_lz4_get_requirements()` for the current platform. SH-4
stepping needs one output block of scratch plus 64 KiB only when combining
linked history with an external dictionary. The host Frame decoder needs
`2*block_size+4` bytes plus 128 KiB for linked frames, or 256 KiB extra for
linked frames with an external dictionary. The host adapter reserves one
arena before stepping; v1.12.0 requests buffers lazily. A header query on
Dreamcast allocates nothing. State and job constructors enforce any selected
limits before allocating scratch. An exceeded limit returns `EFBIG`.

For converter-produced Chunk assets, use this initializer (also used by
the `pvr/chunk_asset` example):

```c
const pvr_chunk_asset_lz4_limits_t limits =
    PVR_CHUNK_ASSET_LZ4_LIMITS;
/* 64 KiB blocks, independent only, at most 131076 bytes of frame scratch. */
```

NULL limits or zero byte caps keep the corresponding compatibility behavior.
These caps are per decoder and exclude context, wrapper, job, allocator, and
service overhead. Borrowed input/output/dictionary storage also remains the
application's responsibility; requirements do not reserve or sum a global
budget.

## Choosing a Frame path

| Consumer | Entry point | Extra frame buffers |
| --- | --- | --- |
| Whole resident section | `pvr_chunk_asset_lz4_decode_direct` | None for independent blocks without a dictionary |
| Synchronous libPVR loader | `pvr_chunk_asset_lz4_decode_for_loader` | Same direct path, with libPVR handling host CRCs |
| Manual steps | `pvr_chunk_asset_lz4_state_create_with_scratch` | Borrow one aligned arena until destruction |
| Queued steps | `pvr_chunk_asset_lz4_job_create_for_service` | Reuse the service arena while active |

On SH-4 a synchronous call writes blocks directly into final storage. Only
linked frames with a dictionary need additional history space. All paths
check exact lengths and the EndMark. Discard output after an error.

For [queued decoding](../../examples/dreamcast/pvr/chunk_asset/chunk-asset.c),
give `pvr_chunk_asset_lz4_service_create_with_scratch` an exclusive,
4-byte aligned buffer. Size it for the largest accepted frame. Keep it
separate from all stacks, input, dictionary and output storage until the
executor has joined and the service has been destroyed. Submit prepared
jobs only to their own service. The original job constructors still use
private scratch even when submitted to a service with an arena.

For eight queued 64 KiB independent frames on Dreamcast, private scratch
totals 512 KiB. One shared arena uses 64 KiB.
Each job still needs its own metadata, context and borrowed buffers.
An undersized arena fails creation with `EFBIG`. No job can borrow it
while another job is decoding.

`<kos/pvr_chunk_asset_lz4_service.h>` is a separately compiled, opt-in adapter
for the shared KOS fiber-service executor. One fixed FIFO can process reusable
decode jobs while yielding between bounded output steps. It owns no executor
thread or stack: the application chooses the shared executor, borrowed fiber
stack, queue capacity, and output budget. Executor shutdown cancels and
finalizes every queued job before the adapter is released.
Normal execution yields after a terminal job as well as after partial decode,
including when a completion callback submits another job. Shutdown drains
cancellations without yielding. Output budgets are not CPU-time guarantees:
an upstream call can decode a whole block for a small output buffer, or multiple
blocks for a large buffer. Callbacks must remain short and nonblocking.

The upstream library sources retain their BSD 2-Clause license in
`upstream/lib/LICENSE`. KOS owns the build flags and asset adapters outside
the submodule. For an update, review the upstream diff and record the new
commit in the parent repository after rebuilding the addon and host tools
and running the adapter regressions. Include the pinned submodule contents
when preparing a standalone source distribution.

The archive is not linked into applications that do not request it. Frame
compression uses heap-backed context storage on Dreamcast so a one-shot
encoder does not place its large state on a normal thread or fiber stack.

The optional [compressed RAM swap adapter](../../doc/manual/virtual.md#compressed-ram-swap)
backs anonymous VM pages with a bounded chunk pool. It uses the Block codec
and a preallocated workspace on the requesting thread.

## Seekable assets

Use KLZS for random reads from a packed file or one AFS member. Keep existing
Block and Frame consumers on their respective formats. KLZS adds an index to
independent raw blocks. It requires its own reader.

```sh
make -C utils/lz4pack
utils/lz4pack/lz4pack sample.bin sample.kls
```

An optional third argument selects 4, 8, 16, 32 (default) or 64 KiB. The
packer stores incompressible blocks verbatim. Compare the final size with
the original because the index and sector padding can outweigh the savings.
A larger block gives the service more work per turn. Measure latency with
the game's other services running.

### Synchronous reads

Link `-lLZ4` and include [kos/lz4_seek.h](../include/kos/lz4_seek.h).
Give `lz4_seek_open` a byte-positioned reader, context and exact packed
length. It reads the header and index immediately. The callback must fill
the requested span and return zero, or set errno and return -1. For example,
a game using `<kosdec/afs.h>` and `-lAFS` can pass a live member as context.

```c
static int read_member(void *ctx, uint32_t offset, void *dst, size_t bytes) {
    size_t used;
    if(kosdec_afs_read(ctx, offset, dst, bytes, &used) != KOSDEC_AFS_OK ||
       used != bytes) {
        errno = EIO;
        return -1;
    }
    return 0;
}
```

Use immutable `lz4pack` output. The packer reopens the temporary file and
compares every decoded block with the source before publishing. Host readers
verify hashes. On Dreamcast both ordinary and `_packed` calls check selected
spans against the member and workspace without a full index or payload scan.

Open with `lz4_seek_open(read_member, &member, member.bytes)`. Check for
NULL. Reserve two blocks of scratch using `lz4_seek_block_size(file)`.
Call `lz4_seek_read(file, offset, dst, bytes, scratch, capacity)` for an
exact range inside `lz4_seek_size(file)`. Only intersecting blocks are read. Whole blocks decode directly into the output and need one
scratch block. Close with `lz4_seek_close(file)` before retiring the member.
The synchronous reader pulls in neither the disc adapter nor the executor.

### Asynchronous ISO reads

Use [kos/lz4_seek_iso.h](../include/kos/lz4_seek_iso.h) with a dedicated
regular file descriptor on `/cd`. Add a decoder to the game's existing
executor before starting it. Set its maximum block size at least as large
as the packer's block size. Zero worker scratch is sufficient.

1. Open with `lz4_seek_iso_open(fd, base, span, decoder, timeout_ms)`.
   Use zero and the packed file length, or a sector-aligned AFS member's
   offset and packed length within that same file. Opening reads the index
   synchronously. Keep the descriptor exclusive until close.
2. Submit `lz4_seek_iso_start(stream, offset, dst, bytes)` from an ordinary
   owner thread. Check for zero. The destination must be main RAM.
3. Call `lz4_seek_iso_poll(stream)` regularly. Zero means pending, including
   backpressure from a full decoder queue. One means the entire range is
   ready. On -1 inspect errno and discard all output. Only submit work
   to an upload engine after success. Retain that output until upload retirement.
4. To interrupt a range, call `lz4_seek_iso_cancel` and continue polling to
   a terminal result. A G1 timeout covers one executing request. It excludes
   decoder queue time. Close with `lz4_seek_iso_close` before closing the
   descriptor or stopping the executor.

The reader groups adjacent blocks into aligned DMA windows. It can read
the next window while the worker decodes the current one. The owner copies
stored blocks. The arena costs `3 * block_size + 4096` bytes
(100 KiB by default) plus eight index bytes per block, fixed handle state,
driver request allocations and the caller's output. Stream long assets in
bounded ranges. The [disc probe](../../tests/lz4-seek-test/dreamcast.c)
demonstrates cancellation, retry and byte comparison.

For [PVM texture streaming](../../doc/manual/textures.md#streaming-a-compressed-archive-to-vram),
use `lz4_seek_iso_read_at` while the stream is idle to parse the directory.
Then queue individual texture ranges by their decoded offsets.

### KLZS layout

All integers are little-endian 32-bit words. Both packed and decoded lengths
must fit a positive signed 32-bit file offset. Empty input is valid.

| Offset | Contents |
| --- | --- |
| 0 | Four ASCII bytes `KLZS` |
| 4 | Decoded byte count |
| 8 | Block size in bytes |
| 12 | Number of blocks, rounding up |
| 16 | XXH32 of the full index |
| 20 | XXH32 of bytes 0 through 19 |
| 24 | One eight-byte entry per block, absolute exclusive end offset followed by XXH32 of the decoded block |

All XXH32 seeds are zero. Payload starts immediately after the index. Each
entry's start is the preceding end. A stored length equal to the decoded
length means verbatim data. A shorter length means one independent raw LZ4
block. Only the final decoded block can be short. The packer pads the file
to 2048 bytes with zeros. Padding is outside the verified payload.

Run `make -C tests/lz4-seek-test test` for the host round trips. For a disc
probe, compile `tests/lz4-seek-test/dreamcast.c` with kos-cc and link with
`-lLZ4`. Place a 4-byte to 256 KiB sample.bin and its sample.kls in the
disc root. Look for `KLZS PASS` on the serial console.

## VMU save payloads

Include [`<kos/vmu_lz4.h>`](../include/kos/vmu_lz4.h) and link `-lLZ4`.
The game chooses this format for its own saves. Existing VMU packages
retain their original interpretation.

1. Set up the ordinary `vmu_pkg_t` metadata. Use `vmu_lz4_bound(bytes)`
   to size a temporary buffer for nonempty game data. Zero indicates an
   error. Smaller output buffers may fail with `ENOSPC`.
2. Call `vmu_lz4_pack(&pkg, data, bytes, buffer, capacity)`. On success,
   `pkg.data` borrows the encoded bytes until `vmu_pkg_build()` copies them.
   Count icons, eyecatch, header and block rounding when budgeting card space.
   Incompressible data can grow.
3. On load, validate the package with `vmu_pkg_parse()`. Check the game
   identifier and save version, then call `vmu_lz4_unpack(&pkg, dst, bytes)`
   with the exact expected size. Keep the package alive through return.
   Only use output after success.

The payload is one standard independent 64 KiB LZ4 Frame with a content
size and checksum. There is no external dictionary. The application owns
format selection, version migration and all [media I/O](../../doc/manual/devices.md#read-and-replace-a-save).

## Persistent Block workers

Use [the two-worker example](../../examples/dreamcast/basic/threading/lz4-block-service/lz4-block-service.c)
for independent raw blocks. Include `<kos/lz4_block_service.h>` and link
`-lLZ4`. This adapter is a separate archive member: plain LZ4 calls still
run synchronously without a service dependency.

For in-place decoding only, define `LZ4_STATIC_LINKING_ONLY` before including
`<lz4.h>`. Allocate `LZ4_DECOMPRESS_INPLACE_BUFFER_SIZE(raw_bytes)` and place
the smaller compressed block at the end. Set `destination_bytes` to the raw
length, not the allocation size. The required margin grew by 33 bytes in
v1.12.0. Rebuild callers; separate source and destination buffers need no padding.

1. Before starting your executor, call `lz4_block_service_add()` once per
   direction you need. Give each worker a separate persistent fiber stack,
   an outstanding-job limit and a maximum uncompressed block size. The encoder
   allocates one fast state sized by the linked codec. Successful jobs
   leave it ready for fast reset. Blocks remain independently decodable,
   and the next job after a compression failure initializes the state again.
2. Zero-initialize a caller-owned `lz4_block_job_t` and set its buffers and
   lengths. Submit with `lz4_block_submit()`. Jobs form the bounded FIFO;
   there is no allocation on submit or during codec work. A full queue
   returns `EAGAIN`. There is no implicit framing, splitting or checksum.
3. Decode directly into final storage with zero scratch, reserve one reusable
   scratch buffer for a postprocess callback, or set destination to NULL to
   consume the decoded block in that scratch. The callback must finish using
   scratch before returning. One block plus callback runs per turn, including
   a yield between jobs. Large blocks can delay sibling services.
4. Poll each accepted job with `lz4_block_poll()`. Keep its buffers alive
   while pending, even after requesting cancellation. Reuse the job after
   success or error. Stop producers, join with `fiber_service_executor_destroy()`,
   then call `lz4_block_service_destroy()` on each worker before releasing any
   still-pending jobs. A failed join is not retirement.

## Dreamcast memory operations

The default `LZ4_SH4ZAM_COPY=1` inlines fixed copies of up to 16 bytes
with byte accesses that work at any alignment. Block and HC use SH4ZAM for
the remaining copies, overlapping moves and fills. The normal KOS link
group provides `libsh4zam.a`. Applications that do not already use those
routines pay for their code in the linked executable.

To compare against the upstream memory operations or minimize code size,
rebuild the addon and relink your application.

```sh
make -C addons/libLZ4 LZ4_SH4ZAM_COPY=0
```

Switching back to the default also requires a rebuild and relink. Neither
direction requires cleaning. Both modes keep the same Block worker and
Frame adapter optimizations. Host tools use the portable codec.

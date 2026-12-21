# Bundled LZ4

KallistiOS builds LZ4 as the optional static archive
`addons/lib/dreamcast/liblz4.a`. From the KOS root, initialize the pinned source
before building the addon or its host tools:

```sh
git submodule update --init addons/liblz4/upstream
```

`upstream/` points to [lz4/lz4](https://github.com/lz4/lz4) at v1.11.1
(`aa4647fad575d01a874aaaadcdbe8e6a40e072f5`). The addon and host tools compile
the same files under `upstream/lib`. The public LZ4 block, high-compression,
Frame and xxHash header paths in `addons/include` link to the pinned headers.

`<kos/pvr_chunk_asset_lz4.h>` supplies the optional LZ4 Frame decoder callback
for versioned Chunk model assets. It accepts one exact frame, checks its
declared content size and dictionary identifier, leaves frame checksums on,
rejects trailing bytes, and exposes a manually stepped decoder with a caller-
selected output budget. Dictionaries remain caller-owned and optional.
Keep previously decoded bytes unchanged until completion. Linked frames
can use this contiguous output as history across steps. The adapter updates
the section CRC with a 1 KiB read-only table shared by all decoders.
The original constructors allocate private scratch for every state or job.
The shared service option below reserves scratch once. Both policies
validate headers and capacity before submission and perform no heap
allocations during stepping.
For upstream 1.11.1, scratch requests are `2*block_size+4` bytes for independent
frames, with another 128 KiB for linked frames, plus context and allocator
overhead. The original entry points still accept all upstream block sizes.

Use `pvr_chunk_asset_lz4_get_requirements()` to inspect a header's advertised
block size, block independence, scratch request, and borrowed buffer sizes.
It allocates only a temporary upstream context, not frame scratch, and does
not validate payload data. State/job `*_create_with_limits()` entry points
enforce a maximum block size, maximum scratch bytes, and optional independent-
block requirement before allocating scratch. `EFBIG` means a header exceeds
the selected policy; `EILSEQ` remains a malformed/inconsistent-header error.
No prior query is required: each constructor checks the header itself.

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
| Synchronous libPVR loader | `pvr_chunk_asset_lz4_decode_for_loader` | Same direct path, with libPVR checking the section CRC |
| Manual steps | `pvr_chunk_asset_lz4_state_create_with_scratch` | Borrow one aligned arena until destruction |
| Queued steps | `pvr_chunk_asset_lz4_job_create_for_service` | Reuse the service arena while active |

Direct decoding allocates a small header context, checks each stored block
and decodes into its final span. It checks exact lengths, EndMark, trailing
bytes and any enabled checksums. Linked frames and dictionaries fall back
to the general Frame decoder. Discard output after an error. Use the
loader callback only where libPVR verifies the decoded CRC before publishing
the section. Standalone decoders verify that CRC themselves.

For [queued decoding](../../examples/dreamcast/pvr/chunk_asset/chunk-asset.c),
give `pvr_chunk_asset_lz4_service_create_with_scratch` an exclusive,
4-byte aligned buffer. Size it for the largest accepted frame. Keep it
separate from all stacks, input, dictionary and output storage until the
executor has joined and the service has been destroyed. Submit prepared
jobs only to their own service. The original job constructors still use
private scratch even when submitted to a service with an arena.

For eight queued 64 KiB independent frames, private scratch totals
1,048,608 bytes. With the same limits, one service uses 131,076 bytes.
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

## VMU save payloads

Include [`<kos/vmu_lz4.h>`](../include/kos/vmu_lz4.h) and link `-llz4`.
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
`-llz4`. This adapter is a separate archive member: plain LZ4 calls still
run synchronously without a service dependency.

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
make -C addons/liblz4 LZ4_SH4ZAM_COPY=0
```

Switching back to the default also requires a rebuild and relink. Neither
direction requires cleaning. Both modes keep the same Block worker and
Frame adapter optimizations. Host tools use the portable codec.

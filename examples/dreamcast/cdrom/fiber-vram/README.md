# Direct disc-to-VRAM DMA with application fibers

This example reads a prepared 256 x 256 linear RGB565 texture (128 KiB, 64
cooked sectors) straight from the optical drive into allocated texture RAM.
It uses `<kos/fiber_disc.h>` with two application-owned fibers, not a service
executor. A sibling keeps doing bounded work while the loader is parked.
The existing disc worker executes the I/O; no new thread or payload staging
buffer is allocated by the example.

## Build and media

Run `make` here in your configured Dreamcast KOS
environment. The host C compiler (`HOST_CC`, default `cc`) builds a small
generator that creates `texture.bin`. Every default build verifies the staged
pixels and exact length on the host. Run `make verify` to repeat this check.
Put this file at the root of your test ISO as `/texture.bin`, alongside the executable packaged with your usual
homebrew boot-image tooling. Use a real mounted data image: launching the ELF
with an empty virtual drive is not a successful test.

The texture is headerless little-endian RGB565, row-major, not twiddled,
compressed, paletted or mipmapped. It has red/green/blue/yellow quadrants and
white borders/diagonals. It must occupy one contiguous, non-interleaved extent,
with no extended-attribute blocks. The example discovers its FAD through `/cd`
metadata before dispatching fibers, checks this layout and the exact file size,
then uses cooked Mode-1 or Mode-2 Form-1 reads. Keep the same disc inserted.
No ISO filename, file-header parser or texture conversion runs inside the DMA
engine. The default filesystem and payload paths are direct, not BIOS.

## Ownership sequence

1. Allocate the texture in the movable heap. Reserve a write with
   `pvr_texture_heap_begin_write`. Keep the returned
   texture-memory aperture. The other aperture has a different byte layout.
2. Submit `fiber_disc_read_dma` into the aligned texture destination.
   No rendering, uploads, or other DMA may touch this allocation yet. This is
   the ordinary one-shot read API, not the RAM-only staged stream API.
3. The main fiber pumps completion and dispatches ready fibers. The loader's
   `fiber_disc_await` parks only that fiber. Do not replace it with
   `cdrom_request_wait`, which would block the owning OS thread.
4. Await returns only after the underlying request and callback retire. Check
   the terminal state and byte counts, then destroy the read and adapter.
   The CPU never reads the texture back from VRAM.
5. Commit the write, or abort after retirement on failure. Submit
   180 frames and retire each tracked scene at COMPLETE, then wait for
   `pvr_wait_render_done` before freeing the texture. A final
   `pvr_wait_ready` alone is not a last-frame texture-lifetime fence.

The main loop has a 30-second application deadline (including queue residence)
in addition to the read's 10-second execution deadline. On application timeout,
it requests shutdown/cancellation and continues pumping and dispatching for a
bounded drain. Cancellation is not permission to release VRAM. If retirement
cannot be established, it panics without freeing live resources. Failed or
partial reads are never rendered. Uncached VRAM does not need data-cache
flushes; the driver handles the transport, not a blanket memory clobber.

## Validation gates

`FIBER-VRAM: PASS` requires an exact transfer, rendering completion and no recorded
PVR pipeline fault. Check the visible quadrant pattern too: completion alone
does not prove correct texture sampling or display output.

The no-media `fiber-disc-contract` probe separately tests cancellation,
timeouts, callback retirement and sibling scheduling with simulated transport.
Those tests do not prove VRAM bus behavior. Live-media emulator execution and
physical Dreamcast execution are separate gates; physical hardware testing is
still required. This is a correctness/lifetime example, not a throughput claim.

# Video and the PVR driver

[Manual](../README.md) · [Previous · Codecs, archives and compression](media.md) · [Next · Textures and VRAM](textures.md)

The [video driver](../../kernel/arch/dreamcast/include/dc/video.h) configures scanout. The [PVR driver](../../kernel/arch/dreamcast/include/dc/pvr.h) registers primitives and renders. [libPVR](../../addons/libPVR/README.md) prepares geometry and assets. Choose a mode compatible with the display and cable before allocating screen-dependent surfaces.

## Check the display separately

Resolve a requested mode and cable combination with `vid_mode_resolve()` before changing display state. Query the active mode with `vid_get_mode()`. Inspect `vid_get_framebuffer_info()` for the selected buffer and `vid_get_scanout_status()` for the display state. A buffer being drawn and a buffer currently visible can differ. Register scanline work with `vid_raster_handler_add()` and retain the handle for removal. Follow [interrupt rules](events.md) in the callback.

Use [`syscall_sysinfo_broadcast()`](../../kernel/arch/dreamcast/include/dc/syscalls.h) in thread context to distinguish the console's factory NTSC, PAL, PAL-M or PAL-N setting. Check for a negative result. The setting does not identify the current signal or cable. To change the border at vertical blank, call `vid_waitvbl()` followed by `vid_border_color(r, g, b)`.

Compare [mode policy](../../examples/dreamcast/video/mode-policy), [framebuffer queries](../../examples/dreamcast/video/framebuffer-query) and [scanout filters](../../examples/dreamcast/video/scanout-filter). For text without a 3D scene, start with [BIOS font](../../examples/dreamcast/video/bfont) or [minifont](../../examples/dreamcast/video/minifont).

## Submit a frame

For a single direct scene use [the frame example](../../examples/dreamcast/drop-in/pvr-frame/main.c).
After `pvr_init_defaults()`, set the opaque and/or translucent callbacks in
`pvr_frame_draw_t` and call `pvr_frame_submit(&frame, &ticket)`. For punch-through,
enable that list at initialization. Return zero from each callback or stop at
a complete primitive boundary. Both success (0) and a stopped frame (1) have a
ticket. A driver error (-1) does not prove that resources are free.

For direct tile-major multipass, initialize the pass layouts with the driver
and call `pvr_frame_submit_passes(masks, count, draw, data, &ticket)`. Set
`masks[p]` to the union of `1u << list` for the lists you will draw in pass
`p`. The driver validates all masks before opening a scene, opens each selected
list in order, advances passes and issues one ticket. A stopped callback
seals the remaining passes empty. Keep the resources for all passes alive
through that ticket. [libPVR can manage those holds and the entire loop](../../addons/libPVR/README.md#movable-bank-textures).

For vertex DMA, explicit render targets or custom scheduling, drive the scene directly.

1. Initialize the PVR for the lists and buffers your program uses. Wait with `pvr_wait_ready()` before beginning another frame.
2. Begin a scene with `pvr_scene_begin()` or select an explicit render target with `pvr_scene_begin_rtt()`. Check errors before touching the target.
3. For direct submission, open the intended list with `pvr_list_begin()`, submit compatible headers and vertices and close it with `pvr_list_finish()`. `pvr_list_current()` observes the open list. It cannot select one.
4. For multipass registration call `pvr_scene_next_pass()` between passes. End the scene once using `pvr_scene_finish()` or its tracked variant.
5. Retain each source until its transfer finishes and each texture until its last render consumer finishes. A completed list flush does not guarantee either display or completion of the scene.

## Wait for the event that matters

```c
int pvr_render_ticket_wait(const pvr_render_ticket_t *ticket,
                           pvr_render_stage_t stage,
                           unsigned int timeout_ms);
```

Use a ticket from a successful `pvr_scene_finish_tracked()`. Select `PVR_RENDER_STAGE_COMPLETE` before reading a rendered texture. Select `PVR_RENDER_STAGE_DISPLAYED` to observe framebuffer presentation. A texture target never becomes a displayed framebuffer through this call. A timeout leaves the underlying work running.

Compare [render tickets](../../examples/dreamcast/pvr/render_ticket), [sized render targets](../../examples/dreamcast/pvr/pvr_rtt_sized), [multipass DMA](../../examples/dreamcast/pvr/multipass_dma) and [hybrid lists](../../examples/dreamcast/pvr/hybrid_lists). If texture readback is stale in Flycast, check render-to-texture buffer readback in the emulator as well as the wait stage, target stride and surface address.

**Common lookups**

[Resource model](#resource-model) · [State machine](#state-machine) · [Submission modes](#submission-modes) · [Depth-boundary validation](#depth-boundary-validation) · [Target hazards](#target-hazards)

## Detailed reference

- [Multipass registration](#multipass-registration)
- [PVR render-ticket contract](#pvr-render-ticket-contract)
- [Holly texture readback](#holly-texture-readback)

## Multipass registration

Copyright (C) 2026 Daniel Fairchild (portions adapted from the upstream PVR list-group work).

### Purpose

This document defines a native KOS design for registering several geometry
passes with the tile accelerator and rendering them as one scene. It is an
implementation contract, not a compatibility API.

The existing one-pass API remains the default. Applications that do not opt
into multipass registration retain the current memory layout, state machine,
and submission cost.

### Hardware model

Multipass registration is one tile-accelerator session followed by one
renderer submission:

1. Initialize the tile accelerator once.
2. Register the enabled lists for pass zero.
3. Wait until every enabled list in that pass has reached its end marker.
4. Select the next pass's object-pointer-block base and allocation policy.
5. Continue list registration without resetting the shared parameter cursor or
   overflow cursor.
6. Repeat until the final pass is complete.
7. Start the renderer once, using one region array that describes every pass.

Continuation deliberately preserves the current parameter write position and
the next overflow-block position. Reinitializing the tile accelerator between
passes would break the shared display list and is not multipass rendering.

The region array is tile-major. All pass entries for tile zero are consecutive,
then all pass entries for tile one, and so on. Each entry contains one control
word followed by the five list pointers:

```
tile 0: pass 0, pass 1, ... pass N-1
tile 1: pass 0, pass 1, ... pass N-1
...
```

The control word uses these fields:

- bit 31: final region; set only on the final pass of the final tile;
- bit 30: preserve the previous tile depth and color; when clear, start
  from the background plane. Clear on pass zero, normally set thereafter;
- bit 29: translucent list is pre-sorted for this pass;
- bit 28: preserve the tile accumulation result; set on every pass except the
  final pass;
- bits 13 through 8: tile Y;
- bits 7 through 2: tile X.

An absent list pointer is `0x80000000`. A present pointer names that pass's
initial object-pointer block for the tile and list.

### Public API

The implementation adds opt-in operations without changing the layout or
behavior of `pvr_init_params_t`:

```
int pvr_init_multipass(const pvr_init_params_t *common,
                       const pvr_pass_config_t *passes,
                       size_t pass_count);

int pvr_init_multipass_depth(const pvr_init_params_t *common,
                             const pvr_pass_config_t *passes,
                             const pvr_pass_depth_t *depth,
                             size_t pass_count);

int pvr_scene_next_pass(void);

int pvr_set_pass_vertbuf_checked(size_t pass, pvr_list_t list,
                                 void *buffer, size_t len,
                                 void **old_buffer);

```

`pvr_pass_config_t` contains the five OPB sizes and the translucent sort policy
for one pass. The supported pass count is one through eight. A count of one
uses the same region and registration behavior as direct `pvr_init()`.

The original initializer retains its clear-first/preserve-later policy.
`pvr_init_multipass_depth()` accepts a required array of CLEAR/PRESERVE values,
copied alongside the existing pass settings. Pass zero must be CLEAR: tile
depth is not inherited across tiles or scenes. Other passes may independently
clear or preserve. Invalid policies are rejected before allocation or VRAM
changes. Neither existing public structure changes layout.

Daniel Fairchild's [Dreamcast tests in KallistiOS PR #1594](https://github.com/KallistiOS/KallistiOS/pull/1594)
distinguish avoiding tile writeout (bit 28) from what the next entry starts
with (bit 30). A later CLEAR redraws the background plane, replacing the
earlier color as well as clearing depth. It is not a framebuffer clear or a
TA restart. Keep PRESERVE when compositing over earlier color. A portal using
CLEAR must redraw any earlier color and occluders it still needs; the flag
applies to all tiles, not just the aperture.

`pvr_scene_next_pass()` closes the current pass, establishes the required
registration boundary, and admits the next pass. It fails on the configured
final pass. `pvr_scene_finish()` closes the final pass and queues the one
renderer submission.

Directly submitted lists need no main-RAM vertex buffer. Assign a
pass-specific allocation only to lists staged in RAM. The established
one-pass checked buffer setter continues to address pass zero.

The API does not expose pass objects, copied context structures, or foreign
work-area conventions. Higher-level scene systems can build over this state
machine without becoming part of the low-level driver.

### Comparison with upstream list continuation

Daniel Fairchild's revised [KOS #1594](https://github.com/KallistiOS/KallistiOS/pull/1594)
(`220276ad`) feeds a mask of pending DMA lists and advances the TA when both
DMA and the required list-done interrupts have arrived. A directly submitted
list synchronizes before using the TA. The separate public flush proposal
[#1595](https://github.com/KallistiOS/KallistiOS/pull/1595) was closed, not merged.

The fork's fully buffered path already advances from the two completion events.
Its mixed path can still wait in `pvr_scene_next_pass()`; it is not the upstream
asynchronous mixed scheduler. Keep explicit flush receipts, render tickets and
the checked timeout contract: a timeout is not permission to continue the TA or
release a borrowed source. The revised example's clip-change separator applies
independently of that scheduling decision.

### Resource model

Multipass storage is allocated only by the two multipass initializers.

For each of the two TA frame banks, VRAM contains:

```
shared parameter buffer
combined initial OPB areas for every pass
shared overflow OPB area
region-array header
tile-major region entries for every pass
frame buffer
```

The initial OPB size is the sum of the enabled per-list bin sizes across every
pass and every tile. The continuation base for pass `p` is the initial OPB base
plus the sizes of passes `0` through `p - 1`. The shared overflow area begins
after all initial pass areas. The existing overflow-count policy applies to the
combined initial area. Daniel Fairchild's [#1594](https://github.com/KallistiOS/KallistiOS/pull/1594)
instead uses the largest single pass as the overflow unit. That saves VRAM
but reduces the capacity of an already configured fork scene: two equally
sized passes and one overflow unit would get half as much overflow space.
Existing initializers keep that budget. To opt into Fairchild's smaller
layout use `pvr_init_multipass_ex()` with
`options.overflow = PVR_PASS_OVERFLOW_LARGEST`. The bank contains the sum of
all initial bins followed by `opb_overflow_count * largest_pass_initial_bytes`;
both the allocator and the programmed TA limit use that exact end. Smaller
overflow capacity may be exhausted by valid geometry; this is a VRAM tradeoff,
not a rendering speed claim. The vertex parameter buffer is unaffected.

For an autosorted pass `p`, set bit `p` of `options.shared_modifier_passes`
to point each tile's translucent modifier slot at that **same region entry's**
opaque modifier bin. Submit opaque
modifier geometry once, enable a translucent polygon bin, and leave the
translucent modifier bin disabled. No second submission, bin or completion
interrupt is requested. Region-array remapping is read-only with respect to
the original binned list. A global switch to presort is refused before
changing either bank while a sharing configuration is active.

The parameter buffer remains shared because continuation preserves the TA
parameter cursor. It therefore keeps the established `vertex_buf_size`
meaning: the total VRAM parameter capacity for the complete scene.

DMA staging metadata is per frame, pass, and list and exists only in the small
opt-in multipass control allocation. The application owns the actual staging
memory. No worker thread or permanent large buffer is added.

Initialization must reject a layout that crosses either 4 MiB frame-bank
boundary. Failure is reported before clearing VRAM or changing live PVR state.

### State machine

The scene tracks both a build pass and a hardware registration pass.

```
IDLE
  -> BUILDING(pass 0)
  -> BUILDING(pass 1) ... BUILDING(pass N-1)
  -> QUEUED
  -> REGISTERING(pass 0)
  -> CONTINUING(pass 1) ... CONTINUING(pass N-1)
  -> RENDERING
  -> COMPLETE
```

Direct submission combines `BUILDING` and `REGISTERING`, as the one-pass path
already does. DMA submission finishes building all passes before registration
begins and reuses the same hardware pass-boundary invariants from IRQ context.

At an intermediate boundary:

- every enabled list for the current pass must be closed;
- every list end interrupt for that pass must be observed;
- no TA-input DMA may remain active;
- rendering must remain inhibited;
- the next pass's OPB base and allocation mask are programmed;
- the continuation register is written and read back;
- per-pass closed, transferred, flushed, and DMAed masks are reset;
- only then may the next pass feed the TA.

At the final boundary, the existing render queue is released instead of
continuing registration.

### IRQ and synchronization invariants

The list-completion IRQ path now compares against the active pass's enabled
mask and applies a final-pass test before releasing the renderer.

An intermediate list-complete interrupt wakes the direct-submission thread or,
for buffered submission, continues the TA and starts the next pass's DMA chain.
It does not toggle `ta_target`, synchronize a new registration bank, clear
`ta_busy`, or start the renderer.

The continuation register sequence and the related OPB base/allocation writes
must be IRQ-serialized with list-completion handling. Application code must
never write continuation while the TA is still accepting the previous pass.

Registration-complete events remain scene-level for compatibility. A new
pass-complete event may be added only if it carries the pass index and cannot
be mistaken for final scene registration.

### Submission modes

#### Direct

`pvr_scene_next_pass()` closes missing lists, waits for the current pass's list
completion, performs continuation, and returns with the next pass ready for
store-queue submission.

#### DMA

Each pass has independent list staging pointers and lengths. Scene construction
advances through passes in main RAM. When the frame is queued, the DMA chain
feeds pass zero. At the end of a hardware pass, continuation occurs before the
first DMA for the next pass begins.

#### Hybrid

The first direct SQ list or explicit flush may occur in any pass. The driver
feeds sealed earlier groups in order, waits for each group's enabled list IRQs,
then continues the TA. From that point pass boundaries run in lockstep. Lists
already sent directly or flushed are not replayed when the scene is queued.
This sequencing adapts Daniel Fairchild's
[mixed-group follow-up](https://github.com/dfchil/KallistiOS/commit/5ca51d2f5e67c9a53dc3d699dcfe38059c28b2a0).

`pvr_list_flush()` still waits for the transfer. To overlap CPU work with
the final list DMA, call `pvr_list_flush_async(list, &ticket)`, build disjoint
RAM lists or do other CPU work, then call `pvr_list_flush_wait(&ticket)`.
The earlier-group catch-up is synchronous in both cases. The overlap follows
the use case in Daniel's [#1595](https://github.com/KallistiOS/KallistiOS/pull/1595);
the explicit one-transfer receipt and recovery rules are fork-specific.

Keep the source unchanged through a successful wait or a retired error.
A timed-out wait **does not** release the source: retry with the same receipt.
An IRQ alone, hardware-idle alone, and list registration alone are not DMA
retirement. A consumed receipt cannot be reused, including after reinit.
Retiring the source does not reopen the list: use the checked buffer setters
between scenes, not a legacy rebind to send an already closed list again.
On a device error stop the scene and retain its buffers until shutdown succeeds.
Shutdown refuses a borrowed async source or an earlier synchronous transfer
whose source is not yet safe. Application code must serialize raw SQ, channel-2
DMA, staging-buffer aliases and scene lifecycle with these APIs.

### Compatibility and failure rules

- `pvr_init()` and every existing one-pass scene function retain their ABI and
  fast path.
- Multipass initialization is rejected for null configurations, zero passes,
  more than eight passes, invalid bin sizes, an all-disabled pass, arithmetic
  overflow, or a VRAM layout that does not fit.
- `pvr_scene_next_pass()` reports `EPERM` outside an active scene, `EALREADY`
  on the final pass, and propagates timeout or hardware-fault results from the
  registration boundary.
- A fault during an intermediate pass makes continuation fail with `EIO`.
  Rendering a partial pass chain is not permitted.
- Shutdown refuses an outstanding flush ticket; it is not a DMA cancel.

### Validation plan

1. ~~Add a host test for combined OPB offsets, tile-major region ordering,
   absent-list markers, and all control-word transitions for one through eight
   passes.~~
2. ~~Verify that the one-pass generated region array is byte-for-byte identical
   to the existing layout.~~
3. ~~Add a direct-submission example that draws distinguishable geometry in at
   least three passes and verifies completion/fault state.~~
4. ~~Add a DMA example with separate per-pass buffers and a hybrid variant that
   flushes selected lists before intermediate boundaries.~~
5. Inject invalid pass transitions, undersized buffers, disabled lists, and a
   deliberately insufficient VRAM configuration.
6. Cross-build the full tree and verify exports and generated documentation.
7. Exercise all examples in an emulator for state-machine failures and
   exceptions.
8. Retain physical-hardware validation gates for timing, overflow behavior,
   sort interaction, and accumulation/depth preservation.

### Depth-boundary validation

The [depth example](../../examples/dreamcast/pvr/multipass_depth) verifies the
actual submitted region controls through the uncached VRAM view after rendering
is idle. Its independent pixel checks exercise legacy/preserve/clear policies
under direct, buffered DMA and hybrid submission. Clear only at the middle
boundary must expose a farther green panel and the blue background where
only the earlier red panel had coverage. The following preserve boundary
must hide a farther yellow panel.

Earlier Flycast runs, using the old color-retention expectation, passed all
submitted control words and all 30 legacy/preserve pixel samples. Each clear
case failed the center sample (red instead of green); the other 12 clear-case
samples passed. The strict test reported three failures out of 45.
An additional OpenGL 4.1 dynarec run reproduced the same three mismatches,
with the same correct region controls; changing renderer did not close the
image-validation gate. With the corrected oracle, a fresh Flycast dynarec
run passed all 30 preserve/legacy samples but failed nine of the 15 CLEAR
samples: the earlier red color remained at the two outer probes and the
center. Do not count the emulator result as hardware confirmation.

This is consistent with the emulator's implementation: its
[parser](https://github.com/flyinghead/flycast/blob/0abac3465dc9547dca5f30f3352fee10b67e34b2/core/hw/pvr/ta_vtx.cpp#L1598)
extracts `z_clear`, but the
[Vulkan drawer](https://github.com/flyinghead/flycast/blob/0abac3465dc9547dca5f30f3352fee10b67e34b2/core/rend/vulkan/drawer.cpp)
and [Vulkan per-pixel drawer](https://github.com/flyinghead/flycast/blob/0abac3465dc9547dca5f30f3352fee10b67e34b2/core/rend/vulkan/oit/oit_drawer.cpp#L352)
do not consult it when drawing subsequent passes. Source inspection plus
correct register-array readback supports an emulator limitation; it does not
replace physical-console verification. Framebuffer emulation must also be
enabled, or pixel reads can return stale memory rather than rendered colors.

### Deferred features

Per-pass tile clip rectangles, cross-pass modifier inheritance, and alternate list
routing require separate checked contracts. They must not be inferred from a
compatibility surface or added as untyped flag words. The core implementation
above provides the registration-bank foundation they need.

## PVR render-ticket contract

PVR render tickets identify one submitted scene without allocating a request
object, worker, queue, or callback. They make the difference between renderer
completion and framebuffer display observable while leaving the established
`pvr_scene_finish()` path unchanged.

### Lifecycle

Call `pvr_scene_finish_tracked()` in place of `pvr_scene_finish()` when a scene
needs an identity. A successful call fills a caller-owned
`pvr_render_ticket_t`; there is no destroy operation. IDs are nonzero and
increase monotonically until PVR shutdown.

The ticket records whether the scene targets a framebuffer or texture. Texture
tickets also preserve the exact destination pointer, rendered width and height,
and memory stride that were accepted for that scene.

| Stage | Guarantee |
| --- | --- |
| `PVR_RENDER_STAGE_QUEUED` | The completed scene has entered the TA pipeline. |
| `PVR_RENDER_STAGE_REGISTERED` | The TA has completed the scene's final registration bank. |
| `PVR_RENDER_STAGE_RENDERING` | The ISP/TSP has started rendering this scene. |
| `PVR_RENDER_STAGE_COMPLETE` | The ISP/TSP no longer writes this scene's target. |
| `PVR_RENDER_STAGE_DISPLAYED` | A framebuffer result has become the scanout source at VBlank. |

`pvr_render_ticket_get_stage()` is a nonblocking snapshot.
`pvr_render_ticket_wait()` waits for a specific ID rather than a global frame
counter. A zero timeout has no deadline; a nonzero timeout is a total
millisecond budget across all wakeups.

### Target hazards

`COMPLETE` is the ownership boundary for a render target. Before that stage,
the application must not read, upload over, release, or reuse the destination.
This applies even if a later CPU or DMA operation would touch only part of the
same allocation, because the hardware render extent is the ticket's complete
target geometry.

For render-to-texture, `COMPLETE` is terminal. The texture never enters the
framebuffer page-flip path, so requesting `DISPLAYED` returns `ENOTSUP`.
Sampling the completed texture in a later scene is permitted after the wait;
sampling it from geometry whose rendering overlaps the producing render is not.

For framebuffer output, `COMPLETE` means drawing has stopped but does not mean
the frame is visible. Wait for `DISPLAYED` when application logic depends on
the page flip itself, such as scanout capture or presentation accounting.

### Diagnostics and shutdown

`pvr_get_pipeline_status()` reports the current and most recently completed
IDs for each stage. Active scene, TA-registration, ISP/TSP-render, and pending
display slots use zero when idle. Historical stage counters never move
backward, including when an unexpected completion interrupt has no active ID.

Tickets cease to be usable after `pvr_shutdown()`. Blocked waiters are woken
and return `ENODEV`; an ID that was never queued returns `ENOENT`. The scene API
remains application-serialized as before, but ticket queries and waits protect
their pipeline snapshots against interrupt updates.

## Holly texture readback

Use `<dc/pvr/pvr_readback.h>` to copy a whole stored texture to main RAM
between scenes. This is an opt-in Dreamcast path, not a replacement for
`pvr_txr_surface_readback()`. The latter still copies on the CPU. Uploads
still use channel 2. No SH4DER driver or private scene hooks are required.

For a completed render target, pass the writing ticket, a separate 32-byte
aligned P1 buffer and the exact surface byte count (a multiple of 32):

```c
pvr_readback_id_t id;
if(pvr_readback_begin(&surface, &writer, pixels, surface.byte_size, &id) == 0) {
    int rc;
    while((rc = pvr_readback_poll(id)) == 0)
        thd_pass();
    /* 1: use pixels. -1/EIO: retired, discard pixels.
       Other errors: keep both buffers and resolve ownership first. */
}
```

The ticket must describe this target and pitch; admission checks COMPLETE,
not DISPLAYED. Pass NULL only for an already idle non-rendered texture.
Use one owner thread and drain earlier access first. Do not issue raw SQ,
external transfers, or render work while the request is outstanding.
A missed deadline is not cancellation: keep polling the same ID. A pending
request blocks PVR shutdown; process exit refuses teardown before destructors.

For a movable texture, first retire its upload or render pin. Use
`pvr_texture_heap_readback_begin(heap, handle, dst, bytes, &id)` and the
same poll. Only that texture is pinned. While its readback is pending,
the same thread may call `pvr_texture_heap_compact_step()` to move other
textures into disjoint holes. Apply every returned handle change as usual.
The source cannot move or be reused until the final poll. The compactor
uses CPU copies, not a second DMA request.
Readback includes the stored codebook and mip levels without untwiddling;
compact VQ reads from storage, not the biased texture address.

### Checks

- Host: `make -C tests/pvr-texture-heap-test test` drives the actual owner
  with controlled register, cache and IRQ boundaries.
- Dreamcast: build the `readback` target in
  [sh4der_world](../../examples/dreamcast/pvr/sh4der_world) for two Chunk
  RTT comparisons and [texture_compaction](../../examples/dreamcast/pvr/texture_compaction)
  for relocated full VQ, compact VQ and twiddled bytes. Run the resulting
  `sh4der-readback.elf` and `heap-readback.elf` and check the serial output.
  These are correctness tests, not throughput measurements.

# HACC for KOS Experimental

[HACC](https://github.com/JiltedValkyrie/HACC) is a header-only library for
layering blend operations on the Dreamcast's main and secondary accumulation
buffers. The SDK pins `388dcc7ba4ee8a4313d31fbece75d3c843ac9985`.

Use `<hacc/hybrid/cel_ramp.h>` for cel shading.
For distance-based material blending, include `<hacc/hybrid/material_lod.h>`.
The palette and fused paths are in `<hacc/hybrid/palette_blend.h>` and
`<hacc/hybrid/fused_blend.h>`. Use the same per-object flags shown below.

Use `<hacc/effects/post/bloom.h>` in place of the retained or wide bloom
headers. Screen bloom samples the previous RGB565 frame. Budget a separate
16 KiB target if depth of field is also enabled.
Use the fork's SH4DER, KOSMOS Maths and SH4ZAM dependencies. From the SDK root
initialize the headers before building the SDK and your game.

```sh
git submodule update --init -- addons/libhacc/upstream addons/libsh4der/upstream addons/libsh4zam/upstream
git submodule update --init -- addons/libkosmaths/upstream
```

Include the fragment in your game Makefile and select flags for the object
that includes `<hacc/hacc.h>`. The standard KOS rules pass `CPPFLAGS` to
the compiler. The flags select KOS pass and tile-window support before HACC
includes its own headers. The normal KOS link gets the PVRX functions from
libPVR on demand. Leave upstream PVRX sources and linker wraps out of the
build. Skip upstream's `make deps`.

```make
include $(KOS_BASE)/addons/libhacc/hacc.mk
effects.o: CPPFLAGS += $(HACC_CPPFLAGS)
```

Use `HACC_CPPFLAGS` for the default MMU-off profile. If the game enables
the MMU with `INIT_MMU`, select `HACC_MMU_CPPFLAGS` for that object.
With the MMU on, KOS maps store queues via the TLB. The latter option omits
KOSMOS Maths' QACR-only debug assertion for that object.

## Draw a fullscreen pass

Compile a program once with `hacc_asm()` and check its return value. Use
`pvr_init_defaults()` or a configuration with direct opaque and translucent
polygon lists. Inside a fresh KOS scene, before opening any lists, call
`hacc_asm_emit_quad(program.insn, program.count, 640.0f, 480.0f)` for a
640 × 480 target. It opens and finishes both lists. Finish the scene through
KOS. Do not use this path with vertex DMA on either list.

For a whole scene between frames, `hacc_asm_exec_quad()` submits the program
and waits for render completion. Use the emitter when the game owns the scene.
Keep all scene and transfer calls on one rendering thread.

## Select effect helpers

Include the individual headers after `<hacc/hacc.h>` using the same flags.

| Header under `hacc/effects/` | Use |
| --- | --- |
| `volume/searchlight_cone.h` | Evaluate a sweeping beam, its footprint and point containment. |
| `volume/cloud_horizon.h` | Budget or reuse a render target and build the translucent horizon context. |
| `volume/canopy_shafts.h` | Shape light shafts and build additive ribbon or translucent gas contexts. |
| `post/ps2_post_chain.h` | Budget post effects and plan shared bloom and depth-of-field storage. |

The plans describe resource use. The game still allocates the surfaces,
submits the scene and retires its render tickets before reusing storage.

## Render into a texture

Initialize a `sh4der_tilecut_t` with the screen dimensions in 32-pixel tiles.
Call `sh4der_tilecut_find()` after PVR startup. It checks the direct-list
configuration. One logical window covers both of KOS's physical banks.

Allocate at least `stride * (height + HACC_PVR021_GUARD_ROWS) * 2` bytes
in texture RAM. The padded render height must fit the initialized screen.
Pass the visible width and height to `hacc_rtt_begin()`. A refused begin
opens no new scene. On success emit the lists and call `hacc_rtt_end()`
with the same window and pass. It waits for COMPLETE and leaves the KOS
render ticket in `pass.ticket`. Keep the target reserved on a failed end.
Stop submitting and recover through PVR shutdown and reinitialization.

## PVRX ownership

- The optional wake and TA fault hooks subscribe to KOS events. Enable after
  startup and disable before shutdown. The OPB switch count uses SH4DER's
  register heuristic. The driver's raw fault counts remain unfiltered.
- Both DMA modes require the completion event and an idle engine. Use a
  32-byte aligned P1 RAM buffer, a P2 VRAM address and whole cache lines.
  The selected aperture interprets the byte offset. The same offset in the
  other aperture generally addresses different data. Use exclusive, retired
  storage between scenes. For movable textures use the KOS heap APIs.
- After a timeout keep both buffers reserved. Poll the corresponding
  `*_busy()` until false and discard the failed result. The legacy void
  `*_end()` calls cannot cancel active DMA. Prefer `pvr_vram_dma_begin()`
  and `pvr_readback_poll()` for explicit asynchronous error reporting.
- Upstream Impulse and retained-bloom hardware experiments can replace
  handlers or restart the ISP directly. Keep them out of a KOS-managed
  render loop. Direct register writes bypass the bridge.

Build [the target test](../../tests/hacc-pvr-test/main.c) with
`gmake -C tests/hacc-pvr-test`. Run `hacc.elf` and `hacc-mmu.elf` separately.
The test checks scene ownership, render tickets, clip submission and DMA.
Inspect secondary-accumulator shading on a console before judging fidelity.

Keep the upstream [MIT license](https://github.com/JiltedValkyrie/HACC/blob/388dcc7ba4ee8a4313d31fbece75d3c843ac9985/LICENSE)
and [third-party notices](https://github.com/JiltedValkyrie/HACC/blob/388dcc7ba4ee8a4313d31fbece75d3c843ac9985/THIRD_PARTY_NOTICES.md)
with the relevant code and assets.

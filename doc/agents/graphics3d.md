# 3D geometry, animation and rendering styles

Task guide for KOS Experimental. Read root `AGENTS.md` first; this is a
routing aid, not permission for broad changes. Owning lane: **Graphics**.

## Scope and entry points

Chunk models/scenes, transforms, culling, collision, deformation, skeleton/skin/morph, lighting, materials and toon/wire paths.

- [libPVR](../../addons/libPVR/README.md) owns Chunk, animation, camera, composition, matrix stacks and collision. Platform math remains in `kernel/arch/dreamcast/math`.
- `addons/libPVR/src/pvr_chunk_model.c`
- `addons/libPVR/src/pvr_chunk_scene.c`
- `addons/libPVR/src/pvr_chunk_render.c`
- `addons/libPVR/src/pvr_chunk_skeleton_affine.c`
- `addons/libPVR/src/pvr_chunk_skin.c`
- `addons/libPVR/src/pvr_lighting.c`
- `addons/libPVR/src/pvr_material.c`
- `addons/libPVR/src/pvr_toon.c`
- [HACC](../../addons/libhacc/README.md) — optional blend programs. Use the
  KOS scene and direct lists. libPVR owns PVRX compatibility, the driver
  owns the TA, render tickets and DMA. Run both [MMU profiles](../../tests/hacc-pvr-test/).
- `addons/libsh4der` — pinned CPU effects; see its README for linked/held APIs,
  custom licenses and renderer ownership. No standalone vendor GPU backend.
- `addons/include/sh4der_kos_world.h`, `examples/dreamcast/pvr/sh4der_world` —
  Chunk reflection capture/reader, prepared surface lighting, pool and spark
  packets. Check the two-pass serial readback, not just the producer image.
- `addons/include/sh4der_kos.h`, `addons/libsh4der/kos/chunk_binding.c` — reusable
  admitted sidecars and Chunk effect/AO/limb-shadow composition; full capability
  status and remaining screen adapters are in `addons/libsh4der/COVERAGE.md`.
- `addons/include/sh4der_kos_geometry.h`, `addons/libsh4der/kos/geometry.c` —
  caller-owned bloom, foot receiver quads and host/load alpha-mask baking.
- `addons/include/sh4der_kos_screen.h`, `addons/libsh4der/kos/screen.c` —
  caller-owned ordered grade packets; `tests/sh4der-screen-test` checks their
  contexts, order, capacity and failures (host context mocks; native link separate).
- `addons/include/sh4der_kos_frame.h`, `addons/libsh4der/kos/frame.c` —
  retained RGB565 sampling and generation-tagged metadata;
  `tests/sh4der-frame-test` provides host and native RTT regressions.
- `addons/include/sh4der_kos_transfer.h`, `addons/libsh4der/kos/transfer.c` —
  caller-polled texture batches. Test with `tests/sh4der-glow-test` and the
  `transfers` target in `examples/dreamcast/pvr/sh4der_scene`.
- `addons/include/sh4der_kos_glow.h`, `addons/libsh4der/kos/glow.c` —
  caller-owned glow maps, uploads and halo/ray/shaft packets;
  `tests/sh4der-glow-test` covers CPU failure paths and a native RTT consumer.
- `addons/include/sh4der_kos_image.h`, `addons/libsh4der/kos/image.c` —
  admitted borrowed images, cached headers/quads and caller-retired uploads.
- `addons/include/sh4der_kos_focus.h`, `addons/libsh4der/kos/focus.c` —
  prepared focus masks, caller blur/mesh; `tests/sh4der-image-test` supplies
  host arithmetic/failure checks and native RTT consumers.
- `addons/include/sh4der_kos_warp.h`, `addons/libsh4der/kos/warp.c` —
  prepared grids and caller scratch for warps, radial blur, pixelation and dither;
  `tests/sh4der-image-test` includes the native stride/twiddled regression.
- `addons/include/sh4der_kos_ca.h`, `addons/libsh4der/kos/ca.c` — prepared
  viewport and complete chromatic channel packets over admitted images.
- `addons/include/sh4der_kos_shafts.h`, `addons/libsh4der/kos/shafts.c` —
  prepared light attenuation and caller shade maps/history/multiply mesh;
  `tests/sh4der-image-test` includes both native consumers.
- `addons/include/sh4der_kos_overlay.h`, `addons/libsh4der/kos/overlay.c` —
  cached untextured overlay headers and complete quads.
- `addons/include/sh4der_kos_lens.h`, `addons/libsh4der/kos/lens.c` —
  host/load vignette and grain, caller-owned grain/hit/flash packets;
  `tests/sh4der-lens-test` provides host and native coverage.
- `addons/include/sh4der_kos_visor.h`, `addons/libsh4der/kos/visor.c` —
  prepared mode resources, thermal mapping and cached-header layers/vignette;
  `tests/sh4der-lens-test` includes host and native visor mode tests.
- `examples/dreamcast/pvr/sh4der_chunk`

Relevant existing documentation (dated claims must be rechecked):

- `doc/history/high-level-3d-capability-audit.md`
- `doc/manual/chunk.md`
- `doc/manual/geometry.md`

## Preserve these boundaries

- Keep matrix order/layout, homogeneous lanes, normal transforms and bounds explicit; 3x4 affine paths are not arbitrary projective matrices.
- Use SH4ZAM directly; approximate power is accepted for specular use but domains/error impact still need evidence.
- Caller-owned workspace and prepared data must outlive submission. Cache/OCRAM policy belongs to the kernel, not renderer-owned register mutation.
- Preserve geometry/material/list compatibility and test style combinations relevant to the change. High-level addon extraction remains unfinished.

## Coordinate before changing

- SH4ZAM
- Assets/compression and texture lifetime
- PVR pipeline
- Cache/MMU/SQ and fiber XMTRX context

## Validation entry points

Host test directories with inspected Makefile targets:

- `tests/animation-test` — candidate `make -C tests/animation-test test` in an assigned checkout.
- `tests/collision-test` — candidate `make -C tests/collision-test test` in an assigned checkout.
- `tests/matrix-camera-test` — candidate `make -C tests/matrix-camera-test test` in an assigned checkout.
- `tests/matrix-compose-test` — candidate `make -C tests/matrix-compose-test test` in an assigned checkout.
- `tests/matrix-stack-test` — candidate `make -C tests/matrix-stack-test test` in an assigned checkout.
- `tests/pvr-geometry-test` — candidate `make -C tests/pvr-geometry-test test` in an assigned checkout.
- `tests/pvr-chunk-model-test` — candidate `make -C tests/pvr-chunk-model-test test` in an assigned checkout.
- `tests/pvr-chunk-render-test` — candidate `make -C tests/pvr-chunk-render-test test` in an assigned checkout.
- `tests/pvr-chunk-scene-integration-test` — candidate `make -C tests/pvr-chunk-scene-integration-test test` in an assigned checkout.
- `tests/pvr-skeleton-affine-test` — candidate `make -C tests/pvr-skeleton-affine-test test` in an assigned checkout.
- `tests/pvr-chunk-skin-test` — candidate `make -C tests/pvr-chunk-skin-test test` in an assigned checkout.
- `tests/pvr-lighting-test` — candidate `make -C tests/pvr-lighting-test test` in an assigned checkout.
- `tests/pvr-material-test` — candidate `make -C tests/pvr-material-test test` in an assigned checkout.
- `tests/pvr-toon-test` — candidate `make -C tests/pvr-toon-test test` in an assigned checkout.
- `tests/sh4der-chunk-effects-test` — Chunk callback/index and bloom projection checks;
  `python3 tests/check-sh4der-source.py` checks the dependency pin and provenance.

Target/example directories (source the assigned checkout's environment and inspect its Makefile before building):

- `examples/dreamcast/pvr/material_gallery`
- `examples/dreamcast/pvr/chunk_toon`
- `examples/dreamcast/pvr/chunk_wire`
- `examples/dreamcast/pvr/chunk_skin`

These are entry points, not a request to run all tests or a claim of success.
Build only in an assigned isolated checkout. Record the exact compiler/flags,
revision and result. Separate host, target-link, emulator and hardware evidence.

## Known gate and task handoff

Uncommitted normal/packet candidates remain experiments; do not enable them by default based on old host/emulator notes.

Before editing, state the bounded bug/feature, file scope, owning checkout,
related decision IDs in `notes.md`, and interface partners. On completion or
interruption, update the assigned private handoff with evidence, remaining dirty
work and one next action. Propose central decision/changelog updates to
integration; do not silently rewrite another subsystem's contract.

SH4DER torch uses prepared caller geometry and fog curves via
`sh4der_kos_torch.h`. The renderer alone applies the129-entry black-fog table
at a safe scene boundary. Cone output uses cached overlay MULTIPLY/BOOST
headers and one existing sink. Native fixture: `tests/sh4der-lens-test`.

SH4DER trail/TAA uses `sh4der_kos_trail.h` retained-image history with exact
producer IDs; no raw scanout parity route. Invalidate before write/failure/cut,
rebind with new generation on resize/replacement and reset public camera state.
Caller owns subsequent readers. Native consumer: `tests/sh4der-temporal-test`.

SH4DER exposure (`sh4der_kos_look.h`) consumes exact retained-frame metadata,
not the last eye output. Dynamic grades reuse overlay headers. Glow feedback
records retain CPU maps by both rendered-frame and map-source identity; unfeed
is a nearest-map estimate, not inversion of clipping or arbitrary screen effects.
Use pre-effect grids for unsupported compositions. Native test: temporal suite.

SH4DER AO includes both host crease bake and screen cavity. The latter uses
`sh4der_kos_ao.h` with retained pre-effect grid, caller luma scratch/map and
existing image MULTIPLY route; it is not depth/normal SSAO. Reproducible host
sidecar bake and native consumer live in `tests/sh4der-ao-test`.

SH4DER full capability mapping is in `addons/libsh4der/COVERAGE.md`. Native
Chunk consumer covers sparse/reversed/repeated indices, prepared skin poses,
AO/torch/effect composition and bone-excluded limb shadows. Textured feet use
host-cooked masks and receiver depth testing. Preserve producer/reader retirement
and rebuild all context users together after PVR ABI changes. Physical hardware
and performance remain separate evidence; helper delivery is not publication.

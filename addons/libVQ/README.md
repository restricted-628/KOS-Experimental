# libVQ

Cook Dreamcast texture payloads on the host or use the optional
[SH-4 encoder](#dreamcast-encoder) for generated content. Build host tools with
`gmake -C addons/libVQ` and test with `gmake -C addons/libVQ test`.
Include `vq_encode.h` and link with `libVQ.a` and the math library.

- `vq_encode_texture` takes RGBA8 images and returns a packed PVR payload
  and, for indexed formats, a separate palette. It supports uncompressed,
  full VQ and high-index compact VQ output, and original and alternate
  trainers. Call `vq_texture_free` to release the result.
- Input can also be BGRA8, RGB8 or BGR8, with optional inversion of a
  supplied alpha channel. For compressed direct-color textures,
  `measure_rms` compares decoded hardware colors against the input to
  compression (after resize, mip generation and dithering).
- The default distance preserves the existing tool behavior. Opt-in
  weighted and frequency-aware metrics favor green and low-frequency
  detail, respectively. These metrics are independent implementations.
  Gamma transforms are not combined with the opt-in metrics. The optional
  direct-color locality order permutes records and indices without changing
  any samples; it is separate from grouped order and has no measured speedup.
- `vq_vqf_size` queries a legacy .VQF file size without training and rounds
  the book count for the encoder. `vq_vqf_write` writes its 12-byte header
  followed by the high-index payload. Skip the header for hardware upload.
- Supply every mip level largest-first for exact authored inputs, or choose
  a generator: legacy fast/quality, alpha-weighted 2x2 or 4x4, or a Fourier
  low-pass with wrap or reflected edges. The latter filters are independent
  implementations with no SDK byte-parity guarantee.
- For the older straight-channel box filter, select `VQ_MIP_LEGACY`
  (`--mipmap=legacy`). For legacy representative rounding, select
  `legacy_vector_quantization` (`--vq-vector-rounding`). The latter
  carries color error across each 2x2 vector before packing 1555, 565,
  or 4444. These are individual stages, not a full compatibility preset.
- `legacy_training` (`--vq-legacy-train`) is an experimental initializer
  using legacy feature coordinates, covariance-axis splits and one packed
  representative update. It accepts direct-color or YUV422 VQ with no,
  half, or full block error diffusion and weights smaller mips during
  partitioning. Pair it with `--mipmap=legacy` for the original box filter.
  Regression tests cover twenty-nine complete files from synthetic R11b
  VqCalc2 and VqCalcGrouped inputs, including generated and supplied mips,
  both dither strengths, both group modes, a full 256-entry codebook,
  a 256x256 mip chain, and the RGB565 YUV mip tail.
  Degenerate output padding and untested inputs are not covered by that
  byte-parity claim. With `--vq-rms`,
  legacy training also reports the pre-update fit RMS separately.
- Grouped VQ accepts an RGB group map with the color image. For mipmapped
  YUV, the final RGB565 word for the 1x1 level uses a dedicated last book slot,
  outside the group counts.
- `vq_encode_private_palette` takes an indexed image and a caller-packed
  16-bit palette, producing the fork's private VQ palette representation
  without allocating a global PVR palette.

## Iterative fitting

Choose this trainer for RGB565, ARGB1555 or ARGB4444 when you want to tune
how the encoder trades color fidelity against spatial detail. Both host
tools accept the same controls. For example, to preserve luminance detail
while giving diagonal variation and chroma less weight, run

```sh
utils/pvrtex/pvrtex -i sign.png --alpha-plane sign-mask.pgm -f argb4444 -c 64 \
    --vq-space yiq --vq-color-weights 1,.8,.7 --vq-band-weights 1,1,1,.5 \
    --vq-iterations 10 --vq-convergence .1 --vq-rms -o sign.dt
```

Any training control selects iterative fitting. Leave them out to retain
the tool's usual trainer. The optional grayscale mask replaces source
alpha before filtering. Supply one matching mask per input level in the
same order. Use `--invert-alpha` to reverse either mask or embedded alpha.
In C, zero-initialize each `vq_image_t`. With RGB8 or BGR8, set `alpha`,
`alpha_bytes` and optional `alpha_stride` for every supplied image. For
RGBA8 or BGRA8, use the embedded alpha. Group labels occupy a separate
input and grouped training ignores alpha. Rebuild callers with the updated
header because image, options and result structures have grown.

Initialize `vq_training_t` with `vq_training_init` and pass its address in
`options.training`. Keep the structure alive until encoding returns.

| Field | Default | Meaning |
| --- | --- | --- |
| `space` | `VQ_SPACE_RGB` | RGB or `VQ_SPACE_YIQ` for luminance and two chroma components |
| `color_weights` | 1, 1, 1 | Per-component gains in the selected space. Alpha has unit gain. |
| `frequency_weights` | 1, 1, 1, 1 | Gains for average, horizontal, vertical and diagonal components of each 2×2 block |
| `iterations` | 5 | Limit of 1–256 codebook updates |
| `convergence_percent` | 0.1 | Stop when relative weighted RMS improvement falls to this percentage or below. Zero disables the tolerance. Range 0–100. |

Gains of 0.0001–1024 apply before squaring. Unit band gains preserve the
spatial squared distance. Fitting scores quantized hardware colors and
retains the best book and its matching indices. When a slot empties, the
next update tries a poorly represented block from a cluster with multiple
members. Duplicate packed colors are skipped. Exact fits and unchanged
books can finish early. Read `fit.iterations`, `fit.used_entries` and
`fit.weighted_rms` from the result. To compare differently weighted runs,
enable `measure_rms` and compare `rms` in decoded 8-bit channel units.
Use unit gamma and default metric. Leave other trainers, vector rounding,
grouping and mip priorities off. This implementation is independent and
may choose different records from historical encoders.

## Dreamcast encoder

With the KOS environment loaded, run
`gmake -C addons/libVQ dreamcast test-runtime.elf`. Add
`-Iaddons/libVQ` to your compile flags and link `addons/libVQ/libVQ-dc.a`
after your objects. The archive exposes the runtime encoder, initializers,
texture release and VQF helpers. See [test_runtime.c](test_runtime.c) for
a complete encode, upload and readback. For a tightly packed 64×64 RGB
image and a separate 8-bit alpha mask, use

```c
#include "vq_encode.h"

int encode_sign(const uint8_t *rgb, const uint8_t *mask, vq_texture_t *out) {
    vq_image_t image = {.rgba = rgb, .bytes = 64*64*3, .width = 64,
                        .height = 64, .alpha = mask, .alpha_bytes = 64*64};
    vq_encode_options_t opts;
    vq_encode_options_init(&opts);
    opts.input = VQ_RGB8;
    opts.format = VQ_ARGB4444;
    opts.entries = 64;
    opts.compact = true;
    opts.mips = VQ_MIP_LEGACY;
    return vq_encode_runtime(&image, 1, &opts, out);
}
```

The runtime encoder uses the iterative defaults when `training` is NULL.
Select a fixed direct-color format above and 1–256 entries. Dimensions
are powers of two from 8 through 1024. For square images use
`VQ_MIP_LEGACY` to average each channel independently or `VQ_MIP_SUPPLIED`
to pass every level largest first through 1×1. Rectangles require
`VQ_MIP_NONE`. Leave other processing options at defaults. Use the host
encoder for YUV422, paletted, grouped or filtered asset processing.

Encoding is synchronous and uses main RAM. Budget 18 bytes per 2×2 block
including indices, plus the physical book and about 164 bytes per training
entry. A 1024×1024 mip chain needs about 6.1 MiB beyond the inputs. Each
assignment pass can compare every block against every entry. Prefer offline
encoding for large static images. Success returns a 32-byte-aligned payload
on Dreamcast. Errors leave the output unchanged. Keep the payload alive
through [upload completion](../../doc/manual/textures.md#compact-vq-codebooks)
and then call `vq_texture_free`.

## Lower-level training and book partitioning

Use `vq.h` for these operations.

- `vq_train_u8` takes packed byte vectors and returns a byte codebook and
  zero-based indices. If the distinct vectors fit, training preserves them
  exactly. Otherwise it splits clusters along an estimated principal axis,
  then refines the representatives against squared byte error.
- `vq_train_grouped_rgb` takes four RGB texels and four **group IDs** per
  input vector. Use it when group boundaries matter more than color error.
  It returns a reordered book, remapped indices and the entry count per group.
- `vq_partition` reorders an existing book without changing which record each
  input vector selects. Use base `256-k` for compact high-index books.

Group IDs are metadata, **not** texture palette indices. In PAL4/PAL8 VQ
each physical codebook entry holds packed palette indices and rendering uses
a separate color palette. Non-mipmapped PAL4/PAL8 textures use native VQ.
For experimental native mip chains use `pvr_txr_surface_alloc_vq` with
`codebook_bytes / 8` physical slots and mipmapping enabled. Pass the exact
payload length to `pvr_txr_surface_upload` with `PVR_TXR_TRANSFER_CPU`.
For Flycast use a mipmapped twiddled surface and expand once with
`pvr_txr_surface_upload_indexed_vq_mips`. [PVM archives](../../doc/manual/textures.md#pvm-texture-archives)
support both choices.
The standalone grouped trainer counts all supplied slots. The texture
encoder owns the YUV mip tail.

Trilinear sampling uses the same cooked mip chain. The renderer owns both
trilinear pass modes and their blend and depth state. This library does not submit either pass.

`vq_shared.h` contains an experimental, lossless RGB565 packer. It merges
only referenced, identical eight-byte vectors. It reuses one book across
independent nonmipmapped index streams and emits already-biased view
descriptors. Upload through the group because a view's nominal book can
include another view's index data. `min_vram_offset` describes placement.

For fixed assets run `vq_shared_pack_exact` on the host. It verifies the final
group before returning. Export the bytes and individual view fields together
as in [the shared VQ example](../../examples/dreamcast/pvr/vq_shared/pack.c).
Keep both immutable and use `vq_shared_dc_open_packed`. Both entry points bind
the views to the actual VRAM allocation without comparing each pair of views
or walking the index maps again. For runtime groups, call `vq_shared_pack_exact` before opening.

On Dreamcast, build with `gmake dreamcast` and link `libVQ-dc.a`.
The linker extracts the shared runtime separately from the encoder.
`vq_shared_dc_open` makes
one synchronous copy into one VRAM allocation, and falls back to reserving
the prefix only when the actual address needs it. The source asset may
then be released. In each scene, obtain read-only header bindings with
`vq_shared_dc_sample`, submit all sampled groups together with
`vq_shared_dc_finish`, and retire them on the matching COMPLETE ticket.
Do not cache those addresses across scenes or edit a live book. This
first owner allows one outstanding render per group; uncertain submission
keeps the allocation pinned. The comparison test is
[vq_shared](../../examples/dreamcast/pvr/vq_shared). Physical rendering and
cache behavior need a retail test.

Use `pvrtex -i image.png -f rgb565 -o image.rawvq` in place of
`vqenc -t image.png`. Use `.kmg` for a KMG header. The `.vq` suffix
in pvrtex retains its existing DTEX meaning.

Both `pvrtex` and `pvrtex-libvq` link the library in a configured KOS
environment. The CLIs own file ingest and containers; `pvrtex-libvq` selects
the alternate trainer without changing palette generation or file packing.
An output filename ending in `.vqf` selects legacy export; `--vq-rms`
reports error from the packed direct-color VQ result.
The alternate trainer uses a fixed refinement budget; the normal tool's
quality parameter does not tune it. Grouped RGB is a library API, not a CLI
mode. To check compact files against source pixels, run
`python3 addons/libVQ/texture_test.py utils/pvrtex/pvrtex-libvq`.
To test full and compact PAL4/PAL8 files with generated or supplied mipmaps,
run `python3 utils/pvrtex/approvaltest/pal-vq-mips.py utils/pvrtex/pvrtex-libvq`.

## Shared-book animation

Use [vq_animation.h](vq_animation.h) for consecutive frames packed into
an exact shared group. `vq_animation_sample(group, first, count, tick,
PVR_IMAGE_LOOP, &image)` selects a borrowed libPVR image view with the
correct sampling address. Use `PVR_IMAGE_ONCE` to hold the last frame or
`PVR_IMAGE_PING_PONG` to reverse at the ends. A successful sample pins the
group even if a later draw fails. Use the shared finish and retire calls
above. The [comparison example](../../examples/dreamcast/pvr/vq_shared/vq_shared.c)
submits two frames beside each other against independently stored images.
This path needs a packable RGB565 group and does not transcode SAN data.

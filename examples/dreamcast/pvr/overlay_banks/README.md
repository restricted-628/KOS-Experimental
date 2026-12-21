# Switching resource banks while drawing

A checkerboard alternates between red and cyan. The yellow panel uses one
shared compact VQ texture. Each disc file contains a private RGB565 image,
the shared image, a raw LZ4 material recipe and a Chunk model. Only the
model and recipe need persistent main RAM. Each activation uses a fresh
material table and the current VRAM handles.

## Build and run

In a configured KOS shell, build the kernel and native addons including
liblz4 and libPVR. From the SDK root run the following commands with GNU
Make 4.3 or newer.

```sh
make -C addons/libOVL
make -C examples/dreamcast/pvr/overlay_banks
```

Boot `overlay-banks.elf` with `a.bin`, `b.bin`, `bad.bin` and `indexed.bin`
at the root of the same ISO9660 disc. Use the direct backend. The host recipe
generates all four files, including deliberate corruption in `bad.bin`.
Keep the executable and disc files from the same build. A successful run
prints `BANKS RESULT failures=0 swaps=200` on the serial console.

Build with `CHECK_PIXELS=1` for `overlay-banks-check.elf`. This version
also waits for DISPLAYED and reads two RGB565 samples after every swap.
Enable framebuffer emulation in Flycast for this variant. Use the regular
build for timing, since waiting for presentation adds a frame boundary.

## What to check

- The indexed fixture converts linear PAL4 through the staged path. A
  conflicting palette binding must fail and release its earlier pin.
- Exhaustion, cancellation and corruption all leave A usable. A suspended
  fiber keeps A alive across the first activation of B. Both banks fit in
  three movable slots. The heap reserves 20,608 bytes including one shared
  4,224-byte compact image. That image loads once per run with 4,096 direct
  bytes and a 128-byte staged tail in direct mode.
- Each mode times 100 switches after setup. Direct mode sends 819,200 private
  texture bytes to VRAM. Staged mode copies the same bytes through main RAM.
  Both include the sector reads for CPU members. `ram` covers the two banks'
  simultaneous loader allocations, including `scratch`. It excludes the
  application, stacks, registry, allocator and drive overhead. `verify_us`
  measures digest input processing. `worst_us` tracks the longest interval
  between draws during prefetch.
- The old generation must drain before compaction. At exit no record may
  retain a reference or pin. Free VRAM must equal the control measurement
  after the first empty heap cycle. The [executable overlay example](../../basic/overlay)
  exercises same-address code replacement separately.

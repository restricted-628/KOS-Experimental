# SDK tests

Use [host tools](../utils/readme.md) to build content and [Dreamcast examples](../examples/dreamcast/readme.md) to run programs. This directory holds regression suites for SDK development. Keep it when building the complete example set. The POSIX clock and SH4ZAM integration examples share fixtures with the host suites. Run commands below from the repository root.

## Run one suite

```sh
gmake -C tests/posix-clock-test test
gmake -C tests/iso9660-lock-test check
```

Check the local Makefile for the target and prerequisites. Some suites compile production sources with simulated devices. Others inspect assembly or require cross tools. In particular, [isotest](isotest/) and [rdtest](rdtest/) contain historical standalone copies of filesystem readers. Use the [ISO9660 locking suite](iso9660-lock-test/README.md) to exercise the live driver.

| Area | Starting points |
| --- | --- |
| Kernel, memory and interrupts | [Heap](mm-heap-test/), [IRQ stack](irq-stack-test/README.md), [VM](vm-test/README.md), [work queues](workqueue-test/README.md) |
| Disc and DMA | [SPI](gdrom-spi-test/), [AICA destination](gdrom-aica-test/), [G2](g2dma-test/) |
| Graphics and assets | [Chunk](pvr-chunk-render-test/), [textures](pvr-texture-heap-test/), [SH4DER](sh4der-chunk-effects-test/), [HACC on Dreamcast](hacc-pvr-test/), [LZ4](lz4-adapter-test/) |
| Sound | [Startup](sound-init-test/README.md), [streaming](sound-stream-test/), [ARM firmware layout](aica-firmware-check/README.md) |
| Peripherals and network | [VMU images](vmufs-image-test/), [microphone](sip-stream-test/), [network retirement](net-retirement-test/README.md) |

## Run the host suites

Initialize the pinned submodules first. Use a separate build tree if another build is active. The runner cleans each selected target before and after its run, including the PVR conversion tools.

```sh
git submodule update --init --recursive
IRQ_STACK_CC=gcc-14 tests/run-host-tests.sh gnu17 clang
```

The second argument selects the host compiler. The command above uses Clang for the sanitizer builds and GCC for the [IRQ header test](irq-stack-test/README.md), where Clang rejects an SH-4 register name. Set `IRQ_STACK_CC` to your local GCC executable or omit it when using GCC throughout. The optional `c23` mode adds `-pedantic` to expose portability issues. The normal SDK build uses GNU17.

The runner includes suites that opt in through [Makefile.host-test](Makefile.host-test) plus the three PVR tool checks. Other tests have separate prerequisites and targets. A passing host run cannot establish console timing, DMA completion or device behavior.

## Check the SDK and manual

```sh
python3 tests/check-sh4zam-source.py
python3 tests/test-check-sh4zam-source.py
python3 tests/check-sh4der-source.py
python3 tests/check-docs.py
```

After building the Dreamcast SDK, `python3 tests/check-pvr-math.py` checks the graphics archives. After `gmake docs`, `python3 tests/check-docs.py --html` also checks the generated handbook. See the [documentation guide](../doc/DOCGUIDE.md) for the publishing workflow.

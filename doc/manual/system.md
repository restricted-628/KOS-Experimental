# Startup, tools and diagnostics

[Manual](../README.md) · [Next · Threads, fibers and services](execution.md)

Start with [Hello](../../examples/dreamcast/hello/Makefile). It exercises the same compiler wrapper, startup code, linker group and runtime as a larger game, without requiring a disc image or network driver.

## First build

Install an SH toolchain using [kos-chain](../../utils/kos-chain/README.md) or use an existing Dreamcast cross compiler. Start at the root of the fork. Use GNU Make, called `gmake` on some hosts.

```sh
git submodule update --init --recursive
test -e environ.sh || cp doc/environ.sh.sample environ.sh
```

Edit [the environment settings](../../doc/environ.sh.sample). Set `KOS_BASE` to this checkout, `KOS_CC_BASE` to the compiler prefix directory and `KOS_MAKE` to your GNU Make executable. Check `KOS_PORTS` before using third-party libraries. In the same shell, run

```sh
. ./environ.sh
"$KOS_MAKE"
"$KOS_MAKE" -C examples/dreamcast/hello
```

Load `examples/dreamcast/hello/hello.elf` with your loader. If the program builds but you see nothing, check the loader and debug output device before changing compiler flags. [Debug I/O](../../include/kos/dbgio.h) selects a destination. [Logging](../../include/kos/dbglog.h) controls the severity of messages that reach it.

The GCC environment uses GNU17 for C and the Dreamcast floating-point ABI selected in the environment. Keep the compiler, headers and libraries consistent. An old archive built with a different ABI can compile successfully at the call site and still fail when linked. For C++ runtime behavior, see the [clock probe](../../examples/dreamcast/cpp/chrono_probe).

## Working with examples

Once Hello prints the requested startup mask, build eight small programs from the repository root. Each directory produces a separate executable. Load one at a time. The build does not run them.

```sh
"$KOS_MAKE" -C examples starter
```

| Example | What to look for |
| --- | --- |
| [Hello](../../examples/dreamcast/hello/hello.c) | Check the MMU, CD-ROM and Maple flags in the startup request. Detect attached devices separately. |
| [First frame](../../examples/dreamcast/basic/first-frame/main.c) | Watch the wheel turn. Hold A to pause or press START to exit. It animates without a controller. |
| [Controller snapshot](../../examples/dreamcast/maple/controller-snapshot/) | Attach a controller before launch. The probe checks capabilities and sample sequence numbers against callbacks. |
| [Fiber mailbox](../../examples/dreamcast/basic/threading/fiber-service-queue/) | Check `KOSFIBERQUEUE` for three messages sent and received. The producer deliberately fills the queue. |
| [Disc routing](../../examples/dreamcast/cdrom/backend-defaults/) | Look for `DISC-DEFAULTS: PASS`. Simulated media exercise direct and BIOS selection without reading physical sectors. |
| [Render tickets](../../examples/dreamcast/pvr/render_ticket/) | Compare off-screen completion with presentation of a framebuffer. |
| [Chunk asset](../../examples/dreamcast/pvr/chunk_asset/) | Follow a generated asset through LZ4 decoding, residency and drawing. The last frame stays on screen for inspection. |
| [Stream status](../../examples/dreamcast/sound/stream-status/) | Listen to generated PCM. Short and empty reads deliberately exercise silence padding. Check the underrun count. |

### Your first frame

Build just the visual example with `gmake -C examples/dreamcast/basic/first-frame` and load `first-frame.elf` from that directory. It needs no texture files or disc image. If the console reports `First frame displayed` but the screen looks wrong, check the video mode and geometry. The message confirms a presentation event, not the contents of the pixels.

1. Compile one libPVR material before the loop. Reuse it for every blade.
2. Copy the controller state and advance a 16-bit angle using elapsed milliseconds. SH4ZAM computes sine and cosine together. Keeping the timestamp current while paused prevents a jump on release.
3. Wait for the PVR, open the opaque list and submit the material followed by the vertex strips. Each fourth vertex ends one strip.
4. Close the scene and wait for the first ticket to reach `PVR_RENDER_STAGE_DISPLAYED`. Later frames can overlap. On exit, drain rendering before shutting down the PVR.

### Choose a build set

Run `gmake -s -C examples list` to see which directories belong to each set in this checkout. Use `gmake -C examples sdk` for the examples that build without external ports. Host tools, the SDK addons and initialized submodules are still required. Use `gmake -C examples ports` after installing the dependencies listed by each optional example. The default `all` builds both sets. Add `-k` to continue after an error and inspect all failed directories.

The [catalog](../../examples/dreamcast/readme.md) marks external dependencies. Read an example’s prerequisites before running it, particularly if it writes storage or needs physical hardware. Keep the source tree layout intact. Some examples compile instrumentation against SDK sources by relative path.

Build the [resident overlay](../../examples/dreamcast/basic/overlay/README.md), [executable mapping](../../examples/dreamcast/basic/mmu/resident-exec/README.md) and [VM overlay](../../examples/dreamcast/basic/overlay-vm/README.md) packages separately. Each guide explains how to select fresh output directories and package the resident and loadable images together.

## Startup and shutdown

Without an explicit `KOS_INIT_FLAGS` declaration the program uses `INIT_DEFAULT`. On Dreamcast this includes Maple, the optical drive and MMU setup. A custom mask replaces the defaults. Add networking with `KOS_INIT_FLAGS(INIT_DEFAULT | INIT_NET);` at file scope. Check [generic initialization](../../include/kos/init.h) and [Dreamcast flags](../../kernel/arch/dreamcast/include/arch/init_flags.h) together before trimming the mask.

Stop new work before returning from `main`. Join worker threads, drain callbacks and release device resources while their interrupts and backing stores are still available. A timeout leaves the owner responsible for cleanup.

## Observe a running program

Measure a repeatable interval with [performance counters](../../kernel/arch/dreamcast/include/dc/perfctr.h). For call profiles, build the [gprof example](../../examples/dreamcast/profiling/gprof). Use the [coverage example](../../examples/dreamcast/profiling/gcov) to distinguish an untested path from a slow one. Keep the exact matching ELF and compare timings under the same clock, instrumentation and workload.

## Link and diagnose

| Symptom | First check |
| --- | --- |
| Missing `Makefile.rules` | Print `$KOS_BASE` in the shell running Make. It must identify this checkout. |
| Undefined Chunk or geometry symbol | Re-source the environment and rebuild the kernel, addons and application. Keep `-lPVR` inside the runtime archive group on custom links. |
| Duplicate fiber symbols | Check the link map for archives from two providers. Link only the complete provider supplied by the selected build. |
| Unexpected arithmetic or layout after updating | Rebuild every consumer of inline functions and public structures, including loadable modules. |
| Failure after loading the ELF | Capture a [stack trace](../../examples/dreamcast/basic/stacktrace) or use the [debugger example](../../examples/dreamcast/basic/gdb_breaking). Resolve addresses against the matching unstripped ELF. |

Use [Conio](../../addons/libconio/README.md) for terminal I/O and [Kosh](../../addons/libkosh/README.md) for a command shell. See the [addon catalog](../../addons/readme.md) for explicit builds and the [utility catalog](../../utils/readme.md) for host tools.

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

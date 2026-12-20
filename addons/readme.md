# Dreamcast addons

[Programmer’s manual](../doc/README.md) · [Build and link](../doc/manual/system.md)

The [aggregate Makefile](Makefile) discovers packages by `kos/$(KOS_ARCH).cnf`. **Aggregate** means the Dreamcast build discovers the package. Check the application link group separately. **Explicit** means follow the component instructions for its build and dependencies. Host tools run on the development machine.

| Library | Build | Purpose |
| --- | --- | --- |
| [libSND](libSND/README.md) | Aggregate | High-level Dreamcast mixing, sound packs, stems, controls and events |
| [libPVR](libPVR/README.md) | Aggregate | High-level graphics, animation, Chunk, cells and texture residency |
| [libconio](libconio/README.md) | Aggregate | Console input and output |
| [libfiber_disc](libfiber_disc/README.md) | Aggregate | Cooperative waits for direct disc requests |
| [libfiber_vblank](libfiber_vblank/README.md) | Aggregate | Deferred VBlank delivery |
| [libgprof](libgprof/) | Aggregate | Call profiling |
| [libkosdec](libkosdec/README.md) | Explicit | Codec, player and archive libraries |
| [libkosext2fs](libkosext2fs/) | Aggregate | ext2 filesystem |
| [libkosfat](libkosfat/) | Aggregate | FAT filesystem |
| [libkosgcov](libkosgcov/) | Aggregate | Coverage instrumentation |
| [libkosh](libkosh/README.md) | Aggregate | Interactive shell |
| [libkosoverlay](libkosoverlay/README.md) | Explicit | Resident overlay runtime |
| [libkosutils](libkosutils/) | Aggregate | Image, spline and configuration helpers |
| [liblz4](liblz4/README.md) | Aggregate | Compression, decoding and bounded services |
| [libnavi](libnavi/) | Aggregate | Navi flash and ATA support |
| [libppp](libppp/) | Aggregate | Point-to-point networking |
| [libpthread](libpthread/) | Aggregate | POSIX thread support |
| [libsh4der](libsh4der/README.md) | Aggregate | CPU effects and rendering adapters |
| [libsh4zam](libsh4zam/README.md) | Aggregate | SH-4 math and matrix operations |
| [libvmdemand](libvmdemand/README.md) | Explicit | Read faults on admitted immutable disc data |
| [libvq](libvq/README.md) | Explicit | Host texture encoding and codebooks |

## Add a library

Use a package Makefile and a `kos/dreamcast.cnf` marker for automatic Dreamcast discovery. The marker can be empty. Keep public includes under `addons/include` for the normal SDK search path. Explicit components can have their own include roots and install targets. Document the archive name, dependencies and link order with the component.

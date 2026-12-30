# Dreamcast add-ons

[Programmer’s manual](../doc/README.md) · [Build and link](../doc/manual/system.md) · [Copy a working feature](../examples/dreamcast/drop-in/README.md)

Run `gmake -C addons` in a configured Dreamcast SDK to build the 17 packages
with a [discovery marker](Makefile). Building an archive does not put it in
every game. The standard Dreamcast link group already includes libPVR and
SH4ZAM. Put any extra libraries **after** the objects that call them.

## Start with a game feature

Use [KOS_COMPONENTS](../doc/manual/projects.md#choose-optional-components) for the Makefile path. For example, `KOS_COMPONENTS = KUI MP` supplies the local player and panel libraries with conio. The link columns below also work in custom builds.

| Task | Package | Link | Working example |
| --- | --- | --- | --- |
| Accept local players | [libMP](libMP/README.md) | `-lMP` | [Lobby](../examples/dreamcast/drop-in/local-players/) → [local and LAN game](../examples/dreamcast/multiplayer/) |
| Open a settings panel | [libKUI](libKUI/README.md) | `-lKUI -lconio` | [Display slider](../examples/dreamcast/drop-in/settings/) also uses `-lMP` for input |
| Draw text and controls | [libconio](libconio/README.md) | `-lconio` | [Canvas in a tracked scene](../examples/dreamcast/drop-in/settings/main.c) |
| Add a developer shell | [libkosh](libkosh/README.md) | `-lkosh -lconio` | [Standalone shell](../examples/dreamcast/conio/kosh/) → [in-game console](../examples/dreamcast/conio/desktop/) |
| Mix sound effects | [libSND](libSND/README.md) | `-lSND` | [Menu click](../examples/dreamcast/drop-in/menu-sound/) also uses `-lMP` → [sound packs and stems](../examples/dreamcast/sound/sound-project/) |
| Compress save data | [libLZ4](libLZ4/README.md) | `-lLZ4` | [VMU package round trip](../examples/dreamcast/drop-in/save-payload/) |
| Transform geometry | [libsh4zam](libsh4zam/README.md) | Standard | [First frame](../examples/dreamcast/basic/first-frame/) |
| Draw sprites or models | [libPVR](libPVR/README.md) | Standard | [Lit model](../examples/dreamcast/drop-in/chunk-model/) · [Sprite cells](../examples/dreamcast/pvr/sprite_cells/) · [Compressed Chunk asset](../examples/dreamcast/pvr/chunk_asset/) adds `-lLZ4` |
| Apply CPU effects | [libsh4der](libsh4der/README.md) | `-lsh4der` | [Chunk effects](../examples/dreamcast/pvr/sh4der_chunk/) |

## Storage, compatibility and profiling

| Package | Selection | Use |
| --- | --- | --- |
| [libkosfat](libkosfat/) | `-lkosfat` | [Browse a FAT volume](../examples/dreamcast/filesystem/browse/) |
| [libkosext2fs](libkosext2fs/) | `-lkosext2fs` | [Write an ext2 file](../examples/dreamcast/filesystem/sd/ext2fs/) on disposable media |
| [libkosutils](libkosutils/) | `-lkosutils` | Image and spline helpers; [textured quad](../examples/dreamcast/gldc/2D_tex_quad/) also requires ports |
| [libnavi](libnavi/) | `-lnavi` | Dedicated Navi hardware only. See [G2 IDE](include/navi/ide.h) and [flash](include/navi/flash.h). |
| [libppp](libppp/) | `-lppp` | [Dial a modem connection](../examples/dreamcast/modem/ppp/) |
| [libpthread](libpthread/) | `-lpthread` | [Signal and join POSIX threads](../examples/dreamcast/pthread/general/) |
| [libgprof](libgprof/) | `kos-cc -pg` | [Collect a call profile](../examples/dreamcast/profiling/gprof/) |
| [libkosgcov](libkosgcov/) | `kos-cc --coverage` | [Measure coverage](../examples/dreamcast/profiling/gcov/) |

## Separate builds and source dependencies

| Component | How to use it |
| --- | --- |
| [libOVL](libOVL/README.md) | [One ELF](../examples/dreamcast/drop-in/overlay/) builds and links `-lOVL` for you. For separate files see [resident and one slot](../examples/dreamcast/basic/overlay/) and [resource banks](../examples/dreamcast/pvr/overlay_banks/). |
| [KOSdec](libkosdec/README.md) | [Choose the archive reader, codec or player](../doc/manual/media.md). Build the individual components you use. |
| [libVQ](libVQ/README.md) | Cook textures on the host by default. The [optional SH-4 encoder](libVQ/README.md#dreamcast-encoder) is a separate archive for runtime content. |
| [HACC](libhacc/README.md) | Header-only. Apply [hacc.mk](libhacc/hacc.mk) to the objects that compile blend programs. See the [target diagnostic](../tests/hacc-pvr-test/). |
| [AVCast](https://github.com/JiltedValkyrie/avcast) | Pinned upstream source at `addons/libavcast/upstream`. No SDK archive or automatic link. |

## Add a library

Use a package Makefile and a `kos/dreamcast.cnf` marker for automatic Dreamcast discovery. The marker can be empty. Keep public includes under `addons/include` for the normal SDK search path. Explicit components can have their own include roots and install targets. Document the archive name, dependencies and link order with the component.

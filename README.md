# KOS Experimental

An independent [KallistiOS](https://github.com/KallistiOS/KallistiOS) fork for Dreamcast development. Direct optical I/O is the default. Enable virtual memory with `INIT_MMU` when your program needs it.

## Build and try a game feature

Follow the [toolchain and environment setup](doc/manual/system.md#first-build) once. Then run these commands at the SDK root using GNU Make.

```sh
. ./environ.sh
"$KOS_MAKE" sdk
"$KOS_MAKE" check-games
```

The first command after setup builds the host tools, kernel and standard add-ons. The checks build standalone programs in temporary project folders. To keep one, copy a [drop-in project](examples/dreamcast/drop-in/README.md) and build it there. See the [project guide](doc/manual/projects.md) for optional libraries, asset conversion and focused checks.

| I want to… | Start here |
| --- | --- |
| Draw my first frame | [First frame](examples/dreamcast/basic/first-frame/) · [Graphics](doc/manual/video.md) |
| Add controls, sound, saves or overlays | [Copy a working feature](examples/dreamcast/drop-in/README.md) |
| Prepare content on the host | [Tool catalog](utils/readme.md) · [Textures](doc/manual/textures.md) · [Models](doc/manual/chunk.md) |
| Choose libraries | [Add-ons](addons/readme.md) · [External ports](https://github.com/KallistiOS/kos-ports) |
| Look up APIs and examples | [Programmer’s manual](doc/README.md) · [Example catalog](examples/dreamcast/readme.md) |
| Work on the SDK itself | [Maintainer checks](tests/README.md) · [History](doc/history/README.md) |

## Resources

[Development wiki](https://dreamcast.wiki) · [KallistiOS community](https://discord.gg/bpDZHT78PA) · [Developer forums](https://dcemulation.org/phpBB/)

## Licensing

Keep attribution when redistributing KallistiOS. See the [KOS license](doc/license/LICENSE.KOS), [component licenses](doc/LICENSE.md) and [contributors](AUTHORS).

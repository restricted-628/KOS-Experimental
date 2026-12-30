# Build a game from components

[Manual](../README.md) · [Set up the toolchain](system.md#first-build) · [Example catalog](../../examples/dreamcast/readme.md)

## Check the feature you need

From the configured SDK root, build once and select a case. The default SDK build leaves games, ports and regression tests alone.

```sh
. ./environ.sh
"$KOS_MAKE" sdk
"$KOS_MAKE" check-list
"$KOS_MAKE" check-games CASES="settings save-payload"
```

Omit `CASES` for all programs. Each starts in a new folder with just its declared sources. The runner checks that the result is a little-endian SH executable and prints its size. The host verifies the PVM against its texture and extracts and compares the AFS and ACX inputs. A successful link does not verify gameplay. The last line for each program tells you what to try when you run it.

Keep a working copy by choosing a new directory. The command refuses existing destinations. Use a path without spaces for the SDK and project.

```sh
python3 examples/check.py --out ../my-games settings asset-pack
cd ../my-games/asset-pack
```

Change `start.txt` and run `"$KOS_MAKE"` there. The project packs the two strings in ID order, turns the archive into C data and links it into the ELF. Load `asset-pack.elf` in your emulator. The console should print the title followed by your new prompt. The same game code reads any replacement message up to 128 bytes. Keep pack order stable when the game uses numeric IDs.

For a direct texture transfer, copy the `pvm-disc` project the same way. Run `"$KOS_MAKE" disc` in that folder with `mkdcdisc` on your path, or set `MKDCDISC` to its full path. Boot `pvm-disc.cdi` so the optical drive contains `tiles.pvm`. The standalone ELF needs that file at the root of a mounted disc.

For a voice bank, copy `voice-bank`. The example decodes a silent clip and reports its unpadded sample count. To use your own unencrypted mono AHX type 0x10 version 6 clip, clean the project and build with `"$KOS_MAKE" VOICE=myclip.ahx`. The clip remains yours when you clean.

## Choose where game work runs

The [bank and service example](../../examples/dreamcast/pvr/overlay_banks/)
runs a complete frame loop with direct disc reads. Start with the ordinary
game thread. Add cooperative jobs when you have bounded work that can run
between frames. Include [game_services.h](../../include/kos/game_services.h)
and declare only the presets you use in static storage.

| Work | Owner and handoff | Preset stack |
| --- | --- | --- |
| Controller input and game rules | Snapshot Maple on the owner. Send values or a retained snapshot to simulation. | `game_simulation_t` 8 KiB |
| Animation and visibility | Prepare the next pose in a free buffer. Publish it to the renderer when complete. | `game_animation_t` 16 KiB |
| Streaming and media | Plan requests or decode bounded slices. Send asset IDs to the owner. | `game_stream_t` 16 KiB |
| GD-ROM | The direct SPI driver owns commands and DMA. The game thread can run [a disc task](../../include/kos/game_disc.h) that awaits those requests. | `game_disc_task_t` 8 KiB |
| PVR and resource banks | The game thread owns libOVL, texture allocation, scene submission and ticket retirement. | Game thread |
| Audio | Prepare commands on a fiber. Keep blocking stream callbacks and DMA on [the sound polling thread](../../kernel/arch/dreamcast/include/dc/sound/stream_service.h) or a dedicated audio owner. | `game_audio_t` 8 KiB |
| Saves | Serialize a stable snapshot incrementally. Hand off VMU I/O to the storage owner. | `game_save_t` 8 KiB |
| Networking | Process queued packets and game state. Leave blocking sockets and protocol timers with their network owners. | `game_network_t` 8 KiB |

All six mailbox presets share one game-owned [service executor](../../include/kos/fiber_service.h).
Register them together before starting it. Each handler processes one copied
pair of words and yields. A pointer in a message remains borrowed. Keep its
storage live until the consumer is done. On `EAGAIN` retain required work
and retry later. For expendable input snapshots you can keep only the newest.
Avoid blocking waits on this thread. Use the math-context executor option if
a handler must preserve XMTRX across a cooperative switch. The listed sizes
are starting budgets. Keep large workspaces outside the stack and measure
your own handlers before shipping.

Direct disc tasks use the attached application thread. Call `fiber_attach`
once and create a `fiber_disc_t`. Use `game_disc_start` and poll from the
main fiber. A poll returning 1 means the task returned. Check the transfer
status inside the task before consuming bytes. During shutdown stop producers,
request disc shutdown, keep pumping until each task returns and destroy its
adapter. Join the service executor before reusing any of its stacks. Keep
bank storage mounted until frame-loop close succeeds.

## Start a C application

With `main.c` in your project, use this Makefile for a menu with local input and sound.

```make
TARGET = menu.elf
KOS_COMPONENTS = KUI MP SND
include $(KOS_BASE)/env/game.mk
```

Set `OBJS` for multiple source files. Put project compiler flags in `CFLAGS` or `CPPFLAGS`, link options in `LDFLAGS` and additional libraries in `LIBS`. Use `KOS_GENERATED` for generated files that `clean` can remove. The [model](../../examples/dreamcast/drop-in/chunk-model/Makefile) and [archive](../../examples/dreamcast/drop-in/asset-pack/Makefile) projects include host conversion rules. Dependencies on the Makefile and included headers refresh consumers. Keep the component list in the Makefile. Clean the project when changing build flags on the command line.

### Choose optional components

Names are case-sensitive. Choose only what the project uses. Selection supplies build inputs. The game still owns startup flags, buffers, devices and shutdown.

| Choose | What the build supplies |
| --- | --- |
| PVR, sh4zam | Standard link group. No selection needed. |
| MP, KUI, conio, kosh, SND | Local players, UI, console, shell and mixer. KUI and kosh pull in conio. |
| LZ4, sh4der, kosutils, kosfat, kosext2fs, navi, ppp, pthread | Standard SDK archives, linked on request. See [add-on uses](../../addons/readme.md). |
| OVL | Runtime archive. Set `KOS_OVERLAYS = bonus.c` to embed freestanding members with a single main.c resident. See the [overlay](../../examples/dreamcast/drop-in/overlay/). |
| VQ | SH-4 runtime encoder and shared texture support. The host texture cooker is separate. |
| AFS, ACX, ADX, AHX, MP2, Duck | Individual archive readers and audio codecs. |
| SFD, TM2X, KVX | SFD includes ADX and AFS. TM2X includes Duck and AFS. KVX includes LZ4. |

For example, `KOS_COMPONENTS = SFD TM2X` selects a single AFS archive for both players. Extra archives use a linker group so request order does not affect dependency resolution. The [component rules](../../env/components.mk) ask the selected optional package Makefiles to update their default archives in place. No installation or edits to KOS-ports are involved. Use the package's own rules for specialized builds such as banked KVX or alternative AHX synthesis. HACC attaches [per object](../../addons/libhacc/hacc.mk). Profiling and coverage are compiler modes. Source-only dependencies have no implicit link step.

### Keep an existing Makefile

Set `KOS_COMPONENTS` before including `env/components.mk`. Keep your existing objects, startup and link command. This example assumes `TARGET` and `OBJS` are already defined.

```make
.DEFAULT_GOAL := all
KOS_COMPONENTS = SFD
include $(KOS_BASE)/env/components.mk
CPPFLAGS += $(KOS_COMPONENT_INCLUDES)
include $(KOS_BASE)/Makefile.rules

all: $(TARGET)
$(TARGET): $(OBJS) $(KOS_CORE_ARCHIVES) $(KOS_COMPONENT_ARCHIVES)
	kos-cc -o $@ $(OBJS) $(KOS_COMPONENT_LIBS) $(LIBS)
```

## Rebuild the SDK

Use a private checkout for a clean rebuild. Run `"$KOS_MAKE" sdk-inputs` to check the required SH4ZAM, LZ4 and SH4DER source markers without compiling. This also runs before `sdk-rebuild` cleans. If a dependency contains local edits, preserve them and build the recorded revision in a separate checkout.

From the SDK root, `"$KOS_MAKE" sdk-rebuild KOS_COMPONENTS="OVL VQ SFD"` cleans and rebuilds the standard SDK and those optional packages with their dependencies. Other optional archives can remain from earlier builds. After changing the compiler, SDK revision or ABI, include every optional package your game uses and clean the game as well.

Use `"$KOS_MAKE" check` to update the standard SDK and run the game checks together. For changes to underlying drivers, ABI or algorithms, select the appropriate [maintainer checks](../../tests/README.md). Network access, hardware, external ports and device writes are outside the game checks.

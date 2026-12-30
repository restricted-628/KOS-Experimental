# Dreamcast example catalog

Build the [eight starter examples](../../doc/manual/system.md#working-with-examples) with `gmake -C examples starter` from the SDK root. Start with [Hello](hello/) for console output or [First frame](basic/first-frame/) for graphics. See [first build](../../doc/manual/system.md#first-build) for toolchain setup.

The default `gmake -C examples` builds the SDK set. Explicit `gmake -C examples all` includes ports. **Ports** marks examples that need external libraries or tools. **Package** marks separate image builders. Run `gmake -s -C examples list` for the automatic sets. Each link opens a source directory. Read its prerequisites before running, particularly if it writes storage or needs physical hardware. See the [manual](../../doc/README.md) for API contracts.

[Getting started](#getting-started) · [Storage and hardware](#storage-and-hardware) · [Multiplayer](#multiplayer) · [Input and accessories](#input-and-accessories) · [Graphics and math](#graphics-and-math) · [Audio](#audio) · [Network](#network) · [Optional ports](#optional-ports)

## Drop-in examples

[Copy a feature](drop-in/README.md) into an empty directory, or build them together with `gmake -C examples drop-in`.

- [Driver frame](drop-in/pvr-frame/) — Draw one triangle and wait for its presentation ticket.
- [Graphics stack](drop-in/graphics/) — Combine a code overlay, HACC render texture, SH4DER and SH4ZAM in one PVR frame.
- [Lit model](drop-in/chunk-model/) — Convert an OBJ, open it once and rotate it with the default camera and light.
- [Code overlay](drop-in/overlay/) — Build, load and call an embedded member in one executable.
- [Asset archive](drop-in/asset-pack/) — Pack two menu strings, embed them and read each entry by ID.
- [Disc texture](drop-in/pvm-disc/) — Pack an indexed PVM, transfer one tile directly from disc to VRAM and draw it.
- [Voice bank](drop-in/voice-bank/) — Stream a mono AHX clip from an ACX member and count the unpadded samples.
- [Display settings](drop-in/settings/) — Adjust a KUI slider with the D-pad and retire its atlas after drawing.
- [Local players](drop-in/local-players/) — Join, toggle ready and reconnect by controller port.
- [Menu sound](drop-in/menu-sound/) — Play a generated click through a libSND stereo mixer.
- [Compressed save](drop-in/save-payload/) — Package, verify and size a VMU save in RAM without writing a card.

## Native showcase

Build these comparisons with `gmake -C examples showcase`. Each program runs independently. Use `gmake -C examples flycast` for the PVR-only DMA and CPU-packed 4:2:2 alternatives. The [manual](../../doc/manual/system.md#measuring-the-showcase) explains the counters and the two YUV builds.

| Start with | Compare |
| --- | --- |
| [PVRMark](pvr/pvrmark/) | Submit the same rings as triangles, [strips](pvr/pvrmark_strips/) and [direct store queue writes](pvr/pvrmark_strips_direct/). Compare vertex bytes, submission time and FPS. |
| [Texture stride](pvr/strided_texture/) | Compare memory use with [compact VQ](pvr/vq_compact/) and watch [render-to-texture](pvr/texture_render/) separate screen frames from passes. |
| [Framebuffer rotation](video/multibuffer/) | Inspect scanout slots. Follow [4:2:0](pvr/yuv_converter/YUV420/) and [4:2:2](pvr/yuv_converter/YUV422/) from planar files to a displayed texture. |
| [DMA speed](basic/dma/speedtest/) | Compare memory paths. Check [disc routing](cdrom/backend-defaults/) separately before using a physical drive. |
| [Thread timing](basic/threading/general/) | Watch timer overruns, then follow work through a [fiber mailbox](basic/threading/fiber-service-queue/). |
| [Controller](maple/controller-snapshot/) | Inspect sample numbers and edges. Use START to leave the [stereo routing example](sound/stream_lr_test/). |

### SDK examples by task

| If you use | Start with these native examples |
| --- | --- |
| GLdc, KGL or third-party texture loaders | [Material gallery](pvr/material_gallery/), [Chunk with SH4DER](pvr/sh4der_chunk/), [texture surfaces](pvr/texture_surface/) and [modifier volumes](pvr/modifier_volume/) |
| Parallax, raylib or Tsunami | [Scrolling harbor](pvr/parallax_showcase/), [sprite cells](pvr/sprite_cells/), [tilemaps](pvr/tilemap/) and [font rendering](video/bfont/) |
| SDL audio or external media players | [ADX with fibers](sound/adx-fiber/), [stream service](sound/stream-service/), [layered music](sound/music-layers/) and [WAV playback](sound/sfxbuf/) |
| Lua, MicroPython or mruby | [First frame in C](basic/first-frame/) and [C++ concurrency](cpp/concurrency/) show native application structure. The interpreters require ports. |
| Optional utility libraries | [C++ clocks](cpp/chrono_probe/), [HTTP server](network/httpd/) and [VMU display](vmu/vmu_lcd/) demonstrate the corresponding SDK facilities. |

## Getting started

- [hello](hello/) — Prints the startup mask and selected services
- [2ndmix](2ndmix/) — Run the original remix of *Stars* with controller snapshots
- [basic](basic/)
  - [animation-playback](basic/animation-playback/) — Demonstrates opt-in, caller-owned clip playback and object/camera/light binding
  - [asic-event-claim](basic/asic-event-claim/) — Claim an ASIC event with disc startup disabled
  - [asserthnd](basic/asserthnd/) — Install a custom assertion handler and trigger it
  - [breaking](basic/breaking/) — Set a breakpoint and inspect the saved program counter
  - [cache-safety](basic/cache-safety/) — Check ranges for data and instruction cache maintenance
  - [cache-transition](basic/cache-transition/) — Exercise cache transitions in normal cache mode
  - [cache-whole](basic/cache-whole/) — Test whole-cache operations in normal cache mode
  - [camera-matrices](basic/camera-matrices/) — Demonstrates checked, caller-owned perspective and look-at matrix construction
  - [collision](basic/collision/) — Demonstrates checked, allocation-free ray, triangle, sphere, capsule, segment, plane, AABB, and OBB geometry
  - [dma](basic/dma/)
    - [g2-state](basic/dma/g2-state/) — Trace a small G2 transfer using allocated sound RAM
    - [speedtest](basic/dma/speedtest/) — Measure five 1 MiB transfers per path with DMAC, store queues and PVR DMA. Use `speedtest-pvr.elf` in Flycast
  - [exec](basic/exec/) — Measure a complete ROM disk read before transferring control to the companion binary
  - [expansion-probe](basic/expansion-probe/) — Identify the expansion device and report its capabilities
  - [first-frame](basic/first-frame/) — Draws a rotating wheel with SH4ZAM and libPVR, reads Maple input and waits for presentation
  - [fpu](basic/fpu/)
    - [exc](basic/fpu/exc/) — Observe floating-point exceptions
    - [fenv](basic/fpu/fenv/) — Inspect the floating-point environment
  - [fs-lifetime](basic/fs-lifetime/) — Check file and mount lifetimes
  - [gdb_breaking](basic/gdb_breaking/) — Initialize the GDB stub and stop at a breakpoint
  - [icache-iix](basic/icache-iix/) — Exercise indexed instruction cache operations with IIX
  - [independent-heap](basic/independent-heap/) — Allocate from two independent memory regions
  - [matrix_stack](basic/matrix_stack/) — Demonstrates bounded caller-owned transform hierarchy state
  - [memtest32](basic/memtest32/) — Report installed RAM and test extended memory
  - [mmu](basic/mmu/)
    - [asid](basic/mmu/asid/) — Map one address to different buffers under two address-space identifiers
    - [demand-disc](basic/mmu/demand-disc/) — Read a page from disc on its first fault
    - [itlb-reset](basic/mmu/itlb-reset/) — Verify instruction TLB reset across valid-entry combinations
    - [mapping-safety](basic/mmu/mapping-safety/) — Exercise checked page mapping and release
    - [nullptr](basic/mmu/nullptr/) — **Deliberate fault** — Install a page handler under the startup MMU and trap an unmapped write
    - [oix-workspace](basic/mmu/oix-workspace/) — Test the cache workspace under address translation
    - [pvrmap](basic/mmu/pvrmap/) — Map just the active framebuffer into P0, draw and retire the mapping before scanout ends
    - [resident-exec](basic/mmu/resident-exec/) **Package** — Load and replace executable pages from a disc image
    - [resident-fault](basic/mmu/resident-fault/) — Handle faults on a resident VM region
    - [resident-file](basic/mmu/resident-file/) — Populate resident pages from a file on disc
    - [resident-pin](basic/mmu/resident-pin/) — Check how pinning constrains page ownership
    - [resident-vm](basic/mmu/resident-vm/) — Exercise resident virtual memory with fibers
    - [tlb-asid](basic/mmu/tlb-asid/) — Test TLB operations on shared and private mappings
  - [overlay](basic/overlay/) **Package** — Builds a resident program and P1 overlays
  - [overlay-vm](basic/overlay-vm/) **Package** — Maps executable overlays through the VM owner
  - [posix_resource](basic/posix_resource/) — Check POSIX priority handling
  - [rtc](basic/rtc/) — Read the RTC counter and convert it to calendar time
  - [scif-status](basic/scif-status/) — Report the serial port configuration
  - [sq-safety](basic/sq-safety/) — Check store queue arguments and ranges
  - [stackprotector](basic/stackprotector/) — Trigger stack corruption detection deliberately
  - [stacktrace](basic/stacktrace/) — Capture a call stack
  - [threading](basic/threading/)
    - [atomics](basic/threading/atomics/) — Coordinate concurrent buffer updates with atomics
    - [barrier](basic/threading/barrier/) — Inspect barrier progress and shared timer overruns
    - [compiler_tls](basic/threading/compiler_tls/) — Check initialized and zero-filled thread-local storage
    - [fiber](basic/threading/fiber/) — Switch between cooperative fibers on caller-owned stacks
    - [fiber-context-probe](basic/threading/fiber-context-probe/) — Run separate fiber context diagnostics
    - [fiber-mmu-probe](basic/threading/fiber-mmu-probe/) — Exercise MMU and store queue state across fiber switches
    - [fiber-service-lifecycle](basic/threading/fiber-service-lifecycle/) — Test queued work and executor startup failures
    - [fiber-service-probe](basic/threading/fiber-service-probe/) — Trace service wakeups and shutdown
    - [fiber-service-queue](basic/threading/fiber-service-queue/) — Tests a full mailbox, interrupt delivery, timeout and cancellation
    - [fiber-service-sync](basic/threading/fiber-service-sync/) — Use events and mutexes inside a service executor
    - [fiber-sync](basic/threading/fiber-sync/) — Synchronize cooperative fibers with events and FIFO mutexes
    - [fiber-vblank](basic/threading/fiber-vblank/) — Check callback order and coalescing across vertical blanks
    - [fiber-vblank-service](basic/threading/fiber-vblank-service/) — Run the VBlank ordering probe through a service executor
    - [general](basic/threading/general/) — Watch a periodic timer during KOS thread creation, waits and joins
    - [lz4-block-service](basic/threading/lz4-block-service/) — Process LZ4 blocks through a fiber service
    - [once](basic/threading/once/) — Coordinate one-time initialization from several threads
    - [posix-clock](basic/threading/posix-clock/) — Check POSIX clocks without setting the RTC
    - [recursive_lock](basic/threading/recursive_lock/) — Acquire and release a recursive lock repeatedly
    - [reentrant_mutex](basic/threading/reentrant_mutex/) — Protect shared state with a reentrant mutex
    - [rwsem](basic/threading/rwsem/) — Compare reader and writer progress alongside periodic timer dispatch
    - [spinlock_test](basic/threading/spinlock_test/) — Test spinlock acquisition under contention
    - [timer-event](basic/threading/timer-event/) — Check shared scheduling of timer events
    - [tls](basic/threading/tls/) — Use thread-specific keys and destructors
    - [tmu1-channel](basic/threading/tmu1-channel/) — Claim the high-resolution timer channel exclusively
    - [vblank-priority](basic/threading/vblank-priority/) — Compare legacy and explicit-priority VBlank callbacks
    - [workqueue-safety](basic/threading/workqueue-safety/) — Check cancellation of queued work
  - [watchdog](basic/watchdog/) — Service the watchdog and observe timeout behavior
- [dev](dev/)
  - [devroot](dev/devroot/) — Enumerate and rewind a device directory
  - [random](dev/random/) — Demonstrates generating random numbers using /dev/urandom
- [cpp](cpp/)
  - [chrono_probe](cpp/chrono_probe/) — Checks C++ clock domains and sleep/yield against KOS, without external assets.
  - [concurrency](cpp/concurrency/) — Exercise standard C++ threading and synchronization
  - [filesystem](cpp/filesystem/) — Check the C++ filesystem implementation
  - [out_of_memory](cpp/out_of_memory/) — Exercise C++ allocation failure handling
- [objc](objc/)
  - [runtime](objc/runtime/) — Inspect Objective-C instance variables at runtime
- [library](library/) — Build two modules and resolve their dependencies at load time
  - [loadable-dependence](library/loadable-dependence/) — Provide symbols to the second module. Build through the parent library example
  - [loadable-dependent](library/loadable-dependent/) — Consume symbols from the first module. Build through the parent library example
- [libdream](libdream/)
  - [320x240](libdream/320x240/) — Draw in a checked 320 × 240 mode using the reported row pitch
  - [640x480](libdream/640x480/) — Fill a 640 × 480 framebuffer using its reported stride
  - [cdfs](libdream/cdfs/) — Report the selected /cd backend, list the root and read README.TXT
  - [keyboard](libdream/keyboard/) — Read ordinary and special keys
  - [lcd](libdream/lcd/) — Send an image to a VMU display
  - [mouse](libdream/mouse/) — Apply each observed motion sample once and keep the glyph on screen
  - [rgb888](libdream/rgb888/) — Write RGB888 pixels using the queried framebuffer layout
  - [spu](libdream/spu/) — Load a sound program and start the ARM
  - [ta](libdream/ta/) — Submit geometry to the tile accelerator
  - [vmu](libdream/vmu/) — Inspect VMU files and icon data
- [profiling](profiling/)
  - [gcov](profiling/gcov/) — Collect code coverage with gcov
  - [gprof](profiling/gprof/) — Collect a call profile with gprof
- [pthread](pthread/)
  - [general](pthread/general/) — Observe KOS timer dispatch while POSIX threads signal and join
- [conio](conio/)
  - [adventure](conio/adventure/) — Play a text adventure and save progress to a file
  - [basic](conio/basic/) — Read a line of console input
  - [conio_dbgio](conio/conio_dbgio/) — Route debug logging to the console
  - [Signal Lab](conio/desktop/) — Control a waveform with KUI and a dropdown KOSH console
  - [kosh](conio/kosh/) — Run an interactive command shell
  - [wump](conio/wump/) — Play a text game using console commands

## Storage and hardware

- [cdrom](cdrom/)
  - [backend-defaults](cdrom/backend-defaults/) — Checks default and BIOS routing using simulated media
  - [bios-read-contract](cdrom/bios-read-contract/) — Check BIOS read wrappers and sector modes with simulated firmware
  - [cdda-status](cdrom/cdda-status/) — Read typed audio playback status from a disc with audio tracks
  - [convenience-routing](cdrom/convenience-routing/) — Check convenience calls without a disc
  - [direct-aica](cdrom/direct-aica/) — Load disc data directly into AICA wave RAM
  - [direct-async](cdrom/direct-async/) — Queue a sixteen-sector DMA read and track its completion
  - [direct-cdda](cdrom/direct-cdda/) — Control CD audio and read subcode through the direct driver
  - [direct-dma-chain](cdrom/direct-dma-chain/) — Check chained DMA requests with an instrumented driver
  - [direct-gaps-stage](cdrom/direct-gaps-stage/) — Stage disc data through expansion memory on a GAPS adapter
  - [direct-geometry](cdrom/direct-geometry/) — Read the table of contents and session geometry
  - [direct-iso9660](cdrom/direct-iso9660/) — Select the direct backend before opening files under `/cd`
  - [direct-lifecycle](cdrom/direct-lifecycle/) — Inspect state transitions in the direct driver
  - [direct-raw-dma](cdrom/direct-raw-dma/) — Check raw DMA contracts using simulated registers
  - [direct-raw-pio](cdrom/direct-raw-pio/) — Test raw programmed I/O using simulated registers
  - [direct-read](cdrom/direct-read/) — Compare sector data from BIOS, direct PIO and direct DMA reads
  - [direct-recovery](cdrom/direct-recovery/) — **Fault injection** — Force a DMA stop and a protection fault to test drive recovery
  - [direct-status](cdrom/direct-status/) — Query drive status through direct programmed I/O
  - [fiber-disc-contract](cdrom/fiber-disc-contract/) — Check the fiber adapter without a disc
  - [fiber-read](cdrom/fiber-read/) — Use application fibers to wait for direct disc DMA
  - [fiber-vram](cdrom/fiber-vram/) — Read a prepared RGB565 texture directly into VRAM
  - [g1-command-ownership](cdrom/g1-command-ownership/) — Check G1 ownership around BIOS commands
  - [media-recognition](cdrom/media-recognition/) — Read media recognition results from the Boot ROM
  - [read-routing](cdrom/read-routing/) — Verify routing for generic sector reads and mode changes
  - [request](cdrom/request/) — Track queued asynchronous disc requests
  - [sector-range](cdrom/sector-range/) — Read through a bounded sector cursor
  - [stream](cdrom/stream/) — Stream part of the final data track through direct staging
  - [stream-bios](cdrom/stream-bios/) — Select BIOS streaming explicitly and compare PIO with DMA
- [filesystem](filesystem/)
  - [browse](filesystem/browse/) — Navigate a FAT volume using controller press events and sample numbers
  - [iso9660-async](filesystem/iso9660-async/) — Exercise asynchronous ISO9660 file operations
  - [pty](filesystem/pty/) — Read a pseudo-terminal in nonblocking mode
  - [sd](filesystem/sd/)
    - [ext2fs](filesystem/sd/ext2fs/) — **Writes SD** — Create or replace `/sd/hello.txt` on an ext2 volume
    - [mke2fs](filesystem/sd/mke2fs/) — **Formats SD** — Create an ext2 filesystem. Use disposable media
    - [speedtest](filesystem/sd/speedtest/) — Compare SD read rates with CRC checking enabled and disabled
- [g1ata](g1ata/)
  - [atatest](g1ata/atatest/) — Compare PIO and DMA reads from an ATA partition
- [flashrom](flashrom/)
  - [read-only](flashrom/read-only/) — Read flash configuration and play history
- [vmu](vmu/)
  - [vmu_clock](vmu/vmu_clock/) — Validates civil-time rules and coherent synchronous and asynchronous clock reads
  - [vmu_game](vmu/vmu_game/) — **Writes VMU** — Install a game from the ROM disk
  - [vmu_lcd](vmu/vmu_lcd/) — Validates LCD descriptors, raw bitmap ordering, orientation, and asynchronous completion
  - [vmu_pkg](vmu/vmu_pkg/) — **Writes VMU** — Store a packaged payload at `/vmu/a1/TESTFILE`
  - [vmufs-safety](vmu/vmufs-safety/) — **Formats VMU** — Erase every file on the first attached card. Use an expendable card or image
- [mie](mie/)
  - [basic](mie/basic/) — Poll MIE/JVS inputs, calibrate pedals and blink outputs

## Multiplayer

- [Beacon Run](multiplayer/) — Race for the beacon with up to four players on one or two Dreamcasts. The [libMP guide](../../addons/libMP/README.md) covers local play, LAN lockstep, rollback, desync recovery, bots, [recording and playback](../../addons/libMP/README.md#saving-and-playing-a-replay) and split-screen layouts.

## Input and accessories

- [maple](maple/) — Identify attached Maple devices and list their functions
  - [controller-snapshot](maple/controller-snapshot/) — Validates coherent controller samples, transitions, capability decoding, and callbacks
  - [keyboard-snapshot](maple/keyboard-snapshot/) — Validates keyboard metadata, key state, and coherent snapshots
  - [lightgun-capture](maple/lightgun-capture/) — Demonstrates scheduled light-gun capture and coherent aim snapshots
  - [mouse-snapshot](maple/mouse-snapshot/) — Validates full mouse conditions, metadata, transitions, and coherent snapshots
  - [sip-buffered](maple/sip-buffered/) — Record buffered microphone samples
- [keyboard](keyboard/)
  - [keyrawtest](keyboard/keyrawtest/) — Read raw keys and inspect keyboard LEDs
  - [keytest](keyboard/keytest/) — Check printable keyboard input
- [lightgun](lightgun/)
  - [basic](lightgun/basic/) — Report light gun coordinates by port
- [rumble](rumble/) — Validates typed vibration effects, device metadata, auto-stop, and asynchronous completion
- [dreameye](dreameye/)
  - [basic](dreameye/basic/) — **Writes host file** — Save the first camera image to `/pc/image.jpg`
  - [sd](dreameye/sd/) — **Writes SD** — Copy stored camera images to an SD card

## Graphics and math

- [video](video/)
  - [bfont](video/bfont/) — Render Latin-1, EUC and Shift-JIS strings using the reported draw pitch
  - [bfont-glyph-query](video/bfont-glyph-query/) — Check glyph queries against the Boot ROM
  - [framebuffer-query](video/framebuffer-query/) — Validates displayed, drawing, and indexed framebuffer surfaces
  - [minifont](video/minifont/) — Draw the small bitmap font over a pitch-aware RGB565 pattern
  - [mode-policy](video/mode-policy/) — Resolves cable-aware 50/60 Hz video modes without installing them
  - [multibuffer](video/multibuffer/) — Label each framebuffer with its offset and pitch, then cycle scanout without redrawing
  - [palmenu](video/palmenu/) — Offer a display mode choice on PAL consoles
  - [scanout-filter](video/scanout-filter/) — Validates physical scanout, display filters, and opt-in raster callbacks
  - [screenshot](video/screenshot/) — **Writes host files** — Press A to save one PPM of a SH4ZAM color cycle through DC Tool
- [pvr](pvr/)
  - [background_plane](pvr/background_plane/) — Replaces the solid background with checked per-scene RGB triangle geometry and verifies its configuration lifetime
  - [cell_asset](pvr/cell_asset/) — Compiles a declarative cell manifest into CELL, then materializes, animates, priority-sorts, and routes one resolved cell sprite across opaque, punch-through, and translucent lists
  - [cheap_shadow](pvr/cheap_shadow/) — Toggle cheap shadow rendering with A
  - [chunk_asset](pvr/chunk_asset/) — Generates a versioned Chunk model asset, cooperatively decodes LZ4 through an opt-in service, destroys that service, and renders through caller-owned deformation and residency
  - [chunk_asset_disc](pvr/chunk_asset_disc/) — Reads a Chunk model asset through direct GD-DMA and optionally a leased GAPS/G2 staging path, then verifies LZ4 decoding and reports separate transport and decode timings
  - [chunk_grid](pvr/chunk_grid/) — Clip an imported Chunk grid in homogeneous coordinates
  - [chunk_joint_seam](pvr/chunk_joint_seam/) — Keeps two posed meshes joined at selected vertices while retaining each mesh's normals and UVs.
  - [chunk_opacity](pvr/chunk_opacity/) — Compiles one glTF mesh with opaque, masked, and blended materials, then routes its prepared strips to the matching PVR lists without duplicating model storage
  - [chunk_resources](pvr/chunk_resources/) — Binds a Chunk model to resident textures and checked materials before shading it
  - [chunk_routed_lighting](pvr/chunk_routed_lighting/) — Shades a host-cooked Chunk receiver with independent light masks inside and outside a modifier volume.
  - [chunk_scene](pvr/chunk_scene/) — Compiles two models with an animated skeleton and independent morph curves, checks numerical pose goldens, and renders their prepared caches without introducing retained scene ownership
  - [chunk_skin](pvr/chunk_skin/) — Binds explicit normalized joint influences, builds a reusable canonical source, and renders a moving deformed pose through constant-time model-index lookup
  - [chunk_spotlight](pvr/chunk_spotlight/) — Moves a prepared cone light across a host-cooked room and checks its falloff in RGB565.
  - [chunk_toon](pvr/chunk_toon/) — Subdivides a prepared Chunk model at a moving scalar shade threshold, preserving attributes and strip winding without per-frame allocation
  - [chunk_volume_asset](pvr/chunk_volume_asset/) — Opens pointer-free CHNK volume data, binds its indices to a model, and iterates collision metadata through the shared modifier-volume topology decoder
  - [chunk_wire](pvr/chunk_wire/) — Draws a prepared Chunk strip as full mesh, outside-boundary, or consecutive-path wireframe geometry using clipped constant-width screen-space quads
  - [clipping](pvr/clipping/) — Combines per-scene pixel bounds with a checked tile-granular user-clip command
  - [fb_tex](pvr/fb_tex/) — Use a framebuffer as a texture
  - [geometry_contract](pvr/geometry_contract/) — Projects caller-owned geometry with bounded frustum clipping, checked material compilation, and established PVR list sinks
  - [hybrid_lists](pvr/hybrid_lists/) — Flushes a buffered translucent list beside direct opaque submission without replaying completed geometry
  - [material_gallery](pvr/material_gallery/) — Compare material settings on procedural geometry
  - [material_recipes](pvr/material_recipes/) — Compiles ordered trilinear and bump headers, plus selectable lightmap/emissive layers, with optional numeric framebuffer and occlusion checks
  - [material_state](pvr/material_state/) — Exercises checked clamp, punch-through, palette, supersampling, and buffered-list controls
  - [modifier_volume](pvr/modifier_volume/) — Toggle modifier volume rendering with A
  - [multipass](pvr/multipass/) — Registers three direct geometry passes under one bounded hardware scene
  - [multipass_apertures](pvr/multipass_apertures/) — Draw five apertures in one tile-major render
  - [multipass_depth](pvr/multipass_depth/) — Checks depth clear/preserve independently of retained color with direct, DMA and hybrid pixel tests
  - [multipass_dma](pvr/multipass_dma/) — Advances three independently buffered passes through DMA and registration interrupts
  - [multipass_hybrid](pvr/multipass_hybrid/) — Combines early list flushes with hardware continuation across three registration passes
  - [overlay_banks](pvr/overlay_banks/) **Package** — Switch Chunk scenes while streaming private and shared textures into movable VRAM
  - [palette](pvr/palette/)
    - [4bpp](pvr/palette/4bpp/) — Generate a radial gradient using a 4-bit palette
    - [8bpp](pvr/palette/8bpp/) — Generate a radial gradient using an 8-bit palette
    - [wormhole](pvr/palette/wormhole/) — Build a palette warp using SH4ZAM radius and angle calculations
  - [parallax_showcase](pvr/parallax_showcase/) — Scroll layers of a harbor scene at different depths
  - [particles](pvr/particles/) — Simulates a caller-owned particle pool and emits hardware sprite cells plus colored polygon trails
  - [pipeline_status](pvr/pipeline_status/) — Checks coherent PVR state, persistent fault records, and bounded interrupt-context event handlers
  - [plasma](pvr/plasma/) — Animate a plasma effect with SH4ZAM turn angles
  - [portal](pvr/portal/) — Composes a clipped second view with foreground occlusion, using separate disjoint-coverage and strict depth-clear routes
  - [proxy_shadow](pvr/proxy_shadow/) — Extrudes a closed directional shadow and compares the receiver mask through a near-plane crossing.
  - [pvrline](pvr/pvrline/) — Scale line normals with SH4ZAM reciprocal square root
  - [pvrmark](pvr/pvrmark/) — Submit independent triangles from a mesh generated with SH4ZAM
  - [pvrmark_strips](pvr/pvrmark_strips/) — Send the same mesh as strips through a libPVR geometry sink
  - [pvrmark_strips_direct](pvr/pvrmark_strips_direct/) — Write each strip vertex directly to a store queue
  - [rain_shelter](pvr/rain_shelter/) — Simulates wind-driven rain under a shelter and compares clear and fogged particle coverage.
  - [render_ticket](pvr/render_ticket/) — Tracks off-screen completion and displayed framebuffer completion with immutable render identities
  - [sh4der_chunk](pvr/sh4der_chunk/) — Apply caller-owned SH4DER effects to Chunk geometry
  - [sh4der_scene](pvr/sh4der_scene/) — Inspect scene effects and their state changes
  - [sh4der_world](pvr/sh4der_world/) — Render world effects with SH4DER and track DMA ownership
  - [sprite_cells](pvr/sprite_cells/) — Samples independent caller-owned cell streams, composes and priority-sorts their state, and emits compact textured PVR sprite packets through SH4ZAM-backed target paths
  - [strided_texture](pvr/strided_texture/) — Compare the storage for a 640-pixel row with the padded 1024-pixel width
  - [techniques](pvr/techniques/) — Exercise secondary buffers and PVR techniques
  - [texture_compaction](pvr/texture_compaction/) — Compact managed textures without an asset disc
  - [texture_render](pvr/texture_render/) — Press A for two passes or B for direct rendering. START reports screen frames and passes
  - [texture_reservation](pvr/texture_reservation/) — Packs multiple checked surfaces into one caller-owned contiguous VRAM reservation
  - [texture_residency](pvr/texture_residency/) — Cycles three textures through two pinned, generation-checked LRU slots using asynchronous DMA
  - [texture_surface](pvr/texture_surface/) — Validates caller-owned texture layouts, bounded uploads/readback, asynchronous DMA, render targets, and YUV conversion
  - [tilemap](pvr/tilemap/) — Compiles bounded rotated/scaled scrolling maps with atlas flips, viewport clipping, wrap/clamp policies and list routing
  - [vq_compact](pvr/vq_compact/) — Stores only the high VQ codebook entries used by a texture and compiles its adjusted sampling address
  - [vq_palette](pvr/vq_palette/) — Uses a VQ codebook as an independent per-texture 16-bit palette for a byte-indexed image
  - [vq_shared](pvr/vq_shared/) — Share one 64-entry VQ codebook between two RGB565 textures
  - [yuv_converter](pvr/yuv_converter/)
    - [YUV420](pvr/yuv_converter/YUV420/) — Pack planar 4:2:0 into macroblocks and wait for asynchronous conversion and display
    - [YUV422](pvr/yuv_converter/YUV422/) — Upload 4:2:2 macroblocks on hardware or build the CPU path with `gmake flycast`
- [sh4zam](sh4zam/)
  - [bruces_balls](sh4zam/bruces_balls/) — Track frame rate and triangle counts as the workload changes
  - [integration](sh4zam/integration/) — Verifies the bundled SH4ZAM 0.8 library, default link integration, alias-safe KOS math bridges, and bounded Chunk model emission

## Audio

- [sound](sound/)
  - [adx-fiber](sound/adx-fiber/) — Exercise ADX decoding with fibers and the startup MMU
  - [cdda](sound/cdda/)
    - [basic_cdda](sound/cdda/basic_cdda/) — Adjust CD audio channels independently
  - [channel-observation](sound/channel-observation/) — Read channel observations from compatible firmware
  - [channel-sync](sound/channel-sync/) — Starts AICA channels 31 and 32 together through checked envelope-aware configurations and one synchronized 64-channel key-on, then verifies coherent firmware snapshots
  - [dsp-control](sound/dsp-control/) — Validates checked DSP program geometry, coherent state, effect-return control, and bounded clearing without requiring authored effect content
  - [music-layers](sound/music-layers/) — Play a resident MIDI fixture with four bank layers
  - [music-live](sound/music-live/) — Exercise live MIDI controls on experimental firmware
  - [port-completion](sound/port-completion/) — Observe completion of the current port playback
  - [port-playback](sound/port-playback/) — Start, update, stop and detach playback
  - [port-reservation](sound/port-reservation/) — Reserve mono and paired ports alongside legacy channels
  - [retained-gain](sound/retained-gain/) — Check gain changes during retained playback
  - [retained-mono-gain](sound/retained-mono-gain/) — Inspect gain changes on a retained mono voice
  - [retained-pcm](sound/retained-pcm/) — Exercise the lifetime of retained PCM samples
  - [retained-start-tl](sound/retained-start-tl/) — Check initial attenuation on retained voices
  - [sequence-live](sound/sequence-live/) — Control a resident sequence during playback
  - [sequence-resources](sound/sequence-resources/) — Publish sequence resources to the sound firmware
  - [sfx](sound/sfx/) — Trigger a sound effect once per button press
  - [sfxbuf](sound/sfxbuf/) — Load WAV files into bounded buffers and use controller press events for playback
  - [spu-lifetime](sound/spu-lifetime/) — Check SPU DMA worker and callback lifetimes
  - [spu-transfer](sound/spu-transfer/) — Validates queued DMA and exact-byte PIO sound-RAM upload and readback requests
  - [stereo-sq](sound/stereo-sq/) — **Writes AICA RAM** — Test stereo PCM16 transfers to two scratch ranges
  - [stream-service](sound/stream-service/) — Runs checked stream polling on one optional thread with caller-owned stack storage and bounded ownership teardown
  - [sound-project](sound/sound-project/) — Stage a pack in the background, fade stems and mix marked cues with libSND
  - [stream-status](sound/stream-status/) — Exercises checked streaming, silence-padded short reads, live controls, progress, underrun accounting, and bounded teardown without external assets
  - [stream_lr_test](sound/stream_lr_test/) — Listen for a left-only 440 Hz tone and inspect the played-byte estimate and underruns
  - [voice-commands](sound/voice-commands/) — Learn two spoken commands with a Maple microphone

## Network

- [Two-console LAN game](#multiplayer) — Discover a host and exchange player input over UDP
- [network](network/)
  - [basic](network/basic/) — Report IPv4 and UDP statistics
  - [dns-client](network/dns-client/) — Resolve a host name to IPv4
  - [httpd](network/httpd/) — Serve HTTP requests from the console
  - [isp-settings](network/isp-settings/) — Read saved network settings
  - [ntp](network/ntp/) — **Sets the clock** — Update the console RTC from an NTP reply
  - [ping](network/ping/) — Send IPv4 echo requests
  - [ping6](network/ping6/) — Acquire an IPv6 prefix and send echo requests
  - [speedtest](network/speedtest/) — Measure socket throughput
  - [udpecho6](network/udpecho6/) — Echo IPv6 datagrams
- [modem](modem/)
  - [basic](modem/basic/) — Connect two modems and exchange data
  - [ppp](modem/ppp/) — Dial a PPP connection through the modem

## Optional ports

These examples teach specific external libraries, tools or formats. Their source paths are unchanged. Install the dependencies for the example you want and build its directory, or run `gmake -C examples ports` for the whole group. The SDK examples above cover related tasks without providing compatibility layers.

### Graphics and UI

- [gldc/2D_tex_quad](gldc/2D_tex_quad/) **Ports** — Load an image and draw a textured quad
- [gldc/basic/gl](gldc/basic/gl/) **Ports** — Render a scene through GLdc
- [gldc/basic/vq](gldc/basic/vq/) **Ports** — Load a VQ texture through GLdc
- [gldc/benchmarks/quadmark](gldc/benchmarks/quadmark/) **Ports** — Benchmark quads
- [gldc/benchmarks/trimark](gldc/benchmarks/trimark/) **Ports** — Benchmark independent triangles
- [gldc/benchmarks/tristripmark](gldc/benchmarks/tristripmark/) **Ports** — Benchmark triangle strips
- [gldc/nehe/nehe02](gldc/nehe/nehe02/) **Ports** — Draw a triangle and a quad
- [gldc/nehe/nehe05](gldc/nehe/nehe05/) **Ports** — Rotate colored geometry
- [gldc/nehe/nehe06](gldc/nehe/nehe06/) **Ports** — Rotate a textured object
- [gldc/nehe/nehe08](gldc/nehe/nehe08/) **Ports** — Combine blending with lighting
- [gldc/nehe/nehe09](gldc/nehe/nehe09/) **Ports** — Animate a field of stars
- [gldc/nehe/nehe16](gldc/nehe/nehe16/) **Ports** — Toggle PVR table fog with X and select the fog mode with Y
- [gldc/nehe/nehe26](gldc/nehe/nehe26/) **Ports** — View a loaded model as a point cloud
- [parallax/bubbles](parallax/bubbles/) **Ports** — Press A to switch sphere types
- [parallax/delay_cube](parallax/delay_cube/) **Ports** — Measure the frame rate of the delayed cube effect
- [parallax/font](parallax/font/) **Ports** — Draw text using Parallax fonts
- [parallax/raster_melt](parallax/raster_melt/) **Ports** — Distort an image with a raster effect
- [parallax/rotocube](parallax/rotocube/) **Ports** — Animate a rotating cube
- [parallax/serpent_dma](parallax/serpent_dma/) **Ports** — Submit a segmented mesh with DMA
- [parallax/sinus](parallax/sinus/) **Ports** — Animate sine-wave bars
- [png](png/) **Ports** — Demonstrates the use of PNG textures, gzip decompression, and drawing text
- [pvr/bumpmap](pvr/bumpmap/) **Ports** — Draw a bump-mapped surface
- [pvr/modifier_volume_tex](pvr/modifier_volume_tex/) **Ports** — Apply modifier volumes to textured polygons
- [pvr/modifier_volume_zclip](pvr/modifier_volume_zclip/) **Ports** — Clip modifier geometry in depth
- [pvr/pvr_rtt_sized](pvr/pvr_rtt_sized/) **Ports** — Inspect stride and allocation size when rendering to a texture
- [raylib/raytris](raylib/raytris/) **Ports** — Play a block-stacking puzzle
- [raylib/texture2d](raylib/texture2d/) **Ports** — Load and draw a 2D texture
- [tsunami/banner](tsunami/banner/) **Ports** — Animate a banner
- [tsunami/font](tsunami/font/) **Ports** — Draw text with Tsunami
- [tsunami/genmenu](tsunami/genmenu/) **Ports** — Handle selection in a generated menu

### Audio and media

- [cpp/modplug_test](cpp/modplug_test/) **Ports** — Play tracker music with libmodplug
- [sdl/sound](sdl/sound/) **Ports** — Check SDL audio playback
- [sound/ghettoplay-vorbis](sound/ghettoplay-vorbis/) **Ports** — Browse and play Vorbis files
- [sound/hello-adx](sound/hello-adx/) **Ports** — Supply `romdisk/test.adx` and the legacy libADX port
- [sound/hello-mp3](sound/hello-mp3/) **Ports** — Supply `romdisk/test.mp3` before building
- [sound/hello-ogg](sound/hello-ogg/) **Ports** — Supply `romdisk/test.ogg` before building
- [sound/hello-opus](sound/hello-opus/) **Ports** — Supply `romdisk/test.opus` before building
- [sound/multi-stream](sound/multi-stream/) **Ports** — Mix simultaneous streams and adjust their levels

### Language runtimes

The mruby examples need the host `mrbc` compiler on `PATH` and a matching Dreamcast port.

- [lua/basic](lua/basic/) **Ports** — Run a Lua script
- [micropython](micropython/) **Ports** — Demonstrates basic usage of the MicroPython kos-port
- [mruby/dreampresent](mruby/dreampresent/) **Ports** — Present slides with mruby
- [mruby/mrbtris](mruby/mrbtris/) **Ports** — Run a block-stacking game written in Ruby

### C++, networking and accessories

- [cpp/clock](cpp/clock/) **Ports** — Display a high-resolution clock
- [cpp/dcplib](cpp/dcplib/) **Ports** — Press A to cycle through PLIB fonts
- [cpp/gltest](cpp/gltest/) **Ports** — Observe C++ object lifetimes in a GL demo
- [network/lftpd](network/lftpd/) **Ports** — Run an FTP server using the lftpd port
- [vmu/vmu_beep](vmu/vmu_beep/) **Ports** — Start and stop the VMU buzzer

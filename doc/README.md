# KOS Experimental programmer’s manual

Start with [your first build](manual/system.md#first-build) and the [eight starter examples](manual/system.md#working-with-examples), then [copy a working feature](../examples/dreamcast/drop-in/README.md) into your project. Each chapter describes how to set up a working example, which resources the caller owns and what to check when a call fails. The public headers define the exact arguments and return values for your checkout.

## System programming

| Chapter | Task |
| --- | --- |
| [01 · Startup, tools and diagnostics](manual/system.md) | Build a program, select initialization flags and locate failures |
| [02 · Threads, fibers and services](manual/execution.md) | Choose an execution context, schedule callbacks and shut down producers |
| [03 · Interrupts, timers and VBlank](manual/events.md) | Reserve an event, defer work and remove handlers |
| [04 · Memory, caches and store queues](manual/memory.md) | Budget RAM, share buffers with DMA and publish code |
| [05 · Virtual memory and overlays](manual/virtual.md) | Map, pin and release pages or execute a resident overlay |

## Storage and peripherals

| Chapter | Task |
| --- | --- |
| [06 · Filesystems and modules](manual/storage.md) | Mount a volume, retain a handle and unload a module |
| [07 · G1 and optical media](manual/disc.md) | Choose a backend, find a track and stream sectors |
| [08 · DMA, G2 and bridge memory](manual/transfer.md) | Choose an engine and determine when memory can be reused |
| [09 · Maple, VMU and system devices](manual/devices.md) | Sample controls, save data and read persistent settings |
| [10 · Networking and communications](manual/network.md) | Bring up an adapter, send packets and diagnose connectivity |
| [Multiplayer](../addons/libMP/README.md) | Add local players, split the screen or play across two consoles |

## Sound and media

| Chapter | Task |
| --- | --- |
| [11 · AICA and sound](manual/audio.md) | Choose a playback path, refill a stream or record sound |
| [12 · Codecs, archives and compression](manual/media.md) | Select a decoder, read an archive member and bound scratch memory |

## Graphics

| Chapter | Task |
| --- | --- |
| [13 · Video and the PVR driver](manual/video.md) | Submit lists and passes, wait for rendering and read back a target |
| [14 · Textures and VRAM](manual/textures.md) | Cook textures, allocate storage and retire resident assets |
| [15 · Sprites, tilemaps and particles](manual/sprites.md) | Animate a cell and bound the work for a scrolling view |
| [16 · Transforms, lighting and animation](manual/geometry.md) | Evaluate a pose, transform geometry and apply material effects |
| [17 · Chunk models](manual/chunk.md) | Import a model, bind its resources and submit a prepared draw |

## Worked paths through the SDK

| Task | Follow the data |
| --- | --- |
| Stream audio from a disc | [Request completion](manual/disc.md#request-completion) → [AICA transfers](manual/transfer.md) → [stream lifecycle](manual/audio.md#stream-lifecycle) |
| Draw a model from an archive | [AFS member](manual/media.md#read-a-texture-archive-inside-afs) → [VRAM layout](manual/textures.md) → [Chunk draw](manual/chunk.md) → [render completion](manual/video.md#wait-for-the-event-that-matters) |
| Save from a game loop | [Copy a sample](manual/devices.md#read-one-coherent-controller-sample) → [schedule work](manual/execution.md) → [replace a save](manual/devices.md#read-and-replace-a-save) |

## Function reference

With the [environment active](manual/system.md), run `gmake docs` from the SDK root using Doxygen. Open `doc/reference/html/index.html`. Use **Topics** to browse a family of calls, **Files** to inspect a header and search for an exact function or type. To use the manual offline, keep the entire generated HTML directory. The generated manual links directly to the local API reference. Links to example directories and other repository files open GitHub. The Markdown edition uses checkout-relative paths.

[Frequently asked questions](FAQ.md) · [Addon catalog](../addons/readme.md) · [Examples](../examples/dreamcast/readme.md) · [Host tools](../utils/readme.md) · [SDK tests](../tests/README.md) · [Licensing](LICENSE.md)

## Maintenance records

[Writing documentation](DOCGUIDE.md) · [Fork differences](../FORK.md) · [Changes](../CHANGELOG.fork.md) · [Design and verification history](history/README.md)

A host test checks software behavior. A target link checks symbols and ABI assumptions. Emulator results apply to that configuration. Timing, cache behavior and device interaction still require a console test.

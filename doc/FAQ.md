# Troubleshooting KOS Experimental

Start with the first operation that failed. Keep its arguments, the return value and any reported `errno` together. After an asynchronous wait, also record the final operation status.

## Build and startup

| Symptom | Check |
| --- | --- |
| Make cannot find the rules | Source the correct environment in the current shell. Check `KOS_BASE` and the [first build](manual/system.md#first-build). |
| Missing headers after a checkout change | Refresh pinned submodules and rebuild consumers. Distinguish [addons](../addons/readme.md) from external [kos-ports](https://github.com/KallistiOS/kos-ports). |
| Program never reaches the first log | Try the [Hello example](../examples/dreamcast/hello) with default flags, check the output device and isolate custom initializers. |
| Old application lost VM or networking | A custom `KOS_INIT_FLAGS` mask replaces the defaults. Check [startup flags](manual/system.md#startup-and-shutdown). |

## Runtime

| Symptom | Check |
| --- | --- |
| All services stop while one reads a file | A blocking call can stall the shared carrier. Check [fiber waits](manual/execution.md) and [direct I/O](manual/disc.md). |
| A timeout is followed by corruption | Identify the last DMA, IRQ or callback user. Retain memory through [retirement](manual/transfer.md). |
| A save fits on an empty card but replacement fails | [Copy-on-write](manual/devices.md#read-and-replace-a-save) needs space for a second chain. |
| A disc is recognized but a track is missing | Compare [mount and CDDA density](manual/disc.md#pick-the-medium-and-destination), then check the format and requested range. |
| An uploaded texture changes unexpectedly | Separate the [cache slot](manual/textures.md) lifetime from [render completion](manual/video.md). Check shared palette banks. |
| An emulator and console disagree | Capture the same input, flags, backend and observed output for each run. Isolate timing, cache maintenance and device behavior separately. |

For distribution and attribution consult the [license guide](LICENSE.md) and [license text](license/LICENSE.KOS). For earlier releases see the [archived questions](history/questions.md).

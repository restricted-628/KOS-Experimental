# Maple, VMU and system devices

[Manual](../README.md) · [Previous · DMA, G2 and bridge memory](transfer.md) · [Next · Networking and communications](network.md)

Maple devices can disappear between discovery and use. Discover by function with `maple_enum_type()` or by port and unit with `maple_enum_dev()`. A multifunction device advertises a separate capability word for each function. Use `maple_dev_function_data()` to retrieve the matching word. See [Maple](../../kernel/arch/dreamcast/include/dc/maple.h).

For Start-to-join, stable controller assignments and split-screen views, see [Multiplayer](../../addons/libMP/README.md).

## Extended Maple commands

Use `maple_queue_function()` to submit a single advertised function and up to 254 payload words in wire order. The queue copies the request, including data needed to retry an AGAIN reply. A busy device returns `MAPLE_EAGAIN`. Inspect and copy the response in the IRQ callback, then call `maple_frame_unlock()` exactly once. A null callback discards the reply and releases the frame automatically.

`maple_queue_exchange()` builds experimental FT10 media status, directory entry, change directory, open, read and close requests. It exposes raw responses. Verify the device's selectors, file handles and reply format before use. VMU block writes separately check all four phases and the final sync. A timeout can leave a sent frame busy until the hardware completes.

## Read one coherent controller sample

```c
#include <dc/maple.h>
#include <dc/maple/controller.h>

int read_pad(cont_snapshot_t *out) {
    maple_device_t *pad = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
    if(!pad)
        return 0;
    return cont_get_snapshot(pad, out) == 0 ? 1 : -1;
}
```

This wrapper returns one for a sample, zero for no controller and minus one for a failed copy. On copy failure, `EAGAIN` means no first sample yet, `ENODEV` calls for rediscovery and `EINVAL` calls for checking the arguments. Do not consume an unchanged output as new input. A [sample callback](../../kernel/arch/dreamcast/include/dc/maple/controller.h) receives a borrowed pointer in interrupt context. Copy any data needed later before returning.

| Input | Interface | Exercise |
| --- | --- | --- |
| Gamepad | [Controller](../../kernel/arch/dreamcast/include/dc/maple/controller.h) | [Snapshot](../../examples/dreamcast/maple/controller-snapshot) |
| Text and pointing | [Keyboard](../../kernel/arch/dreamcast/include/dc/maple/keyboard.h), [mouse](../../kernel/arch/dreamcast/include/dc/maple/mouse.h) | [Keyboard](../../examples/dreamcast/maple/keyboard-snapshot), [mouse](../../examples/dreamcast/maple/mouse-snapshot) |
| Scan position | [Light gun](../../kernel/arch/dreamcast/include/dc/maple/lightgun.h) | [Capture](../../examples/dreamcast/maple/lightgun-capture) |
| Image and sound | [DreamEye](../../kernel/arch/dreamcast/include/dc/maple/dreameye.h), [microphone](../../kernel/arch/dreamcast/include/dc/maple/sip.h) | [Camera](../../examples/dreamcast/dreameye), [buffered input](../../examples/dreamcast/maple/sip-buffered) |
| Feedback | [Rumble](../../kernel/arch/dreamcast/include/dc/maple/purupuru.h), [VMU display](../../kernel/arch/dreamcast/include/dc/vmu_fb.h) | [Rumble](../../examples/dreamcast/rumble), [LCD](../../examples/dreamcast/vmu/vmu_lcd) |

## Read and replace a save

Try the [in-memory save example](../../examples/dreamcast/drop-in/save-payload/main.c) first. It checks an LZ4 payload after packaging and reports the block count before any device access.

1. Identify the memory card and query `vmufs_get_volume_info()`. Budget enough free blocks for an entire replacement. With `VMUFS_OVERWRITE` the old chain remains allocated while the new one is written. A same-size update can fail for lack of space.
2. Build a [VMU package](../../kernel/arch/dreamcast/include/dc/vmu_pkg.h) with `vmu_pkg_build()` and pass the resulting bytes and length to [VMUFS](../../kernel/arch/dreamcast/include/dc/vmufs.h). A package describes the file contents. The directory entry, allocation chains and bank selection belong to VMUFS.
3. For an asynchronous operation, retain request inputs, outputs and callback data. `vmufs_request_wait()` observes terminal storage status. `vmufs_request_wait_callback()` also covers callback delivery. Calling the latter on the callback dispatcher fails with `EDEADLK`. Call `vmufs_request_destroy()` only after the callback returns.
4. When loading, pass the actual available byte count to `vmu_pkg_parse()`. A return of `-1` rejects the package. On success keep the backing bytes for as long as pointers into them are used.

Games may opt into [LZ4 payloads](../../addons/libLZ4/README.md#vmu-save-payloads)
before building a package. The package and VMUFS calls stay the same.

See the [package example](../../examples/dreamcast/vmu/vmu_pkg) and [filesystem checks](../../examples/dreamcast/vmu/vmufs-safety). Check the example's write behavior before using a card containing saves. A successful replacement does not certify recovery from every interruption.

## Retrieve a camera image

Pass unit 1 of the camera to `dreameye_get_image_timed()` with a stored image number from `0x02` through `0x21` and a nonzero overall timeout in milliseconds. The output is an allocated image buffer on `MAPLE_EOK`. On `MAPLE_EAGAIN` the port or frame is busy. `MAPLE_ETIMEOUT` stops new submissions. The driver still owns any frames already in flight until their completion path consumes them.

## Console settings

For a logical flash block, `flashrom_read_block()` validates the map, bounds, ID and CRC. The output holds the newest valid 60-byte payload. Request `flashrom_block_info_t` separately for the logical ID and physical record number. The return is zero on success or a negative flash error. Check this result before using either output.

Use [flash configuration](../../kernel/arch/dreamcast/include/dc/flashrom.h) to read persistent settings. Keep a read failure distinct from an unset option. Do not write factory information as part of device discovery. The [system clock](../../include/kos/rtc.h) and [VMU clock](../../examples/dreamcast/vmu/vmu_clock) are separate devices. Use the [timer](../../include/kos/timer.h) for elapsed time.

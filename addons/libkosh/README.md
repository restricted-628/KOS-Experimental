# Kosh addon

Editable in-tree source from [KallistiOS/libkosh](https://github.com/KallistiOS/libkosh),
commit `535a1f04c141aa61ae176dc2d11c373ab8b6c493`. Upstream history remains
available in that repository; this is a source snapshot, not a history merge.
Original author notices are retained. License: [KOS License](../../doc/license/LICENSE.KOS),
as identified by the KallistiOS kos-ports libkosh recipe.

Kosh depends on the fork's bundled Conio addon. The local Makefile uses the in-tree addon
build, configured KOS C standard and dependency files without rewriting any
kos-ports headers. Public headers use a relative in-tree link.

After loading this checkout's KOS environment:

```sh
make -C addons/libconio
make -C addons/libkosh
make -C examples/dreamcast/conio/kosh
```

Include `<kosh/kosh.h>` and `<conio/conio.h>`, then link `-lkosh -lconio`.
Archives live in `addons/lib/dreamcast`; the standard KOS search order selects
them before kos-ports. Neither library is added to the default kernel link group
or automatically started. Applications still own initialization and shutdown.

## In-game dropdown

Use [console.h](include/console.h) to create a private shell. A 640×480
example uses `kosh_console_create(74, 8)`. Allow eight pixels per column and
16 per row plus 60 pixels for the header and prompt. The panel starts closed.
It slides from the top over 180 ms and reverses smoothly on another toggle.

- For a [Maple keyboard and mouse](../libconio/README.md#maple-keyboard-and-mouse),
  poll `conio_maple_poll` once per update. Use the returned keys in order.
  While open, send Escape on right click and Page Up or Page Down for
  positive or negative wheel movement. The KUI integration does the wheel
  routing for you.
- Feed translated keys to `kosh_console_key` first. Backtick and tilde
  toggle focus. Escape closes. Forward only unconsumed keys to the game
  or GUI. A controller can call `kosh_console_show` and send the same keys.
- Call `kosh_console_update` once per tick with elapsed milliseconds,
  including while closing. Draw last with `kosh_console_draw` in an open
  [Conio canvas](../libconio/README.md#drawing-in-an-application-scene).
- Tab completes the command name or lists matching names. Up and Down
  recall 16 entries and restore the draft. Page Up and Page Down scroll
  through 96 lines. Use `kosh_console_printf` for debug messages or
  optionally bind Conio output. The editor remains separate from the log.
- Use `kosh_console_run` to run a command with echo and history. The
  dropdown initially exposes help, echo, history, clear and close. Only explicitly
  registered game commands are added. The standalone shell still owns
  its filesystem and machine-control commands.

KOSH also works without a GUI. To add windows and dialogs, use the
[optional KUI integration](../libKUI/README.md#pair-kui-with-kosh) for
keyboard and pointer routing and drawing order.

## Optional tool input

For an application-owned serial or development channel, zero one
`kosh_receiver_t` per input stream. Call
`kosh_console_feed(shell, &receiver, bytes, length)` from the game thread.
CR, LF and CRLF complete a command even when input arrives in fragments.
The receiver discards an invalid or overlong line through its terminator.
Other lines in the batch still run. Only supply trusted command input.
The receiver shares console history and output and keeps its own line
buffer. It never opens a device or changes the on-screen edit field.

## Development commands

Include [kosh/debug.h](include/debug.h) and pass a zeroed `kosh_debug_t`
to `kosh_debug_attach(&debug, shell)` on the game thread. Use only in
trusted development builds with Maple initialized. Detach on that same
thread before destroying the console. The default registry omits these
commands. Attaching alone changes no device or trap settings.

| Command | Operation |
| --- | --- |
| `heap` or `heap dump` | Show allocator counters. Dump also sends allocator statistics to the system debug output, including outstanding blocks with a `KM_DBG` kernel. |
| `device rumble A2` | Request one finite pulse from the specified vibration unit. |
| `device lcd A1` or `device blank A1` | Replace the LCD with a checkerboard or blank it. No VMU filesystem access. |
| `traps`, `traps set 0x08`, `traps restore` | Inspect flags and trap enables, set the current thread's mask, or restore the original mask. Enabling an exception can halt the game. |
| `serial` | Report the current SCIF rate, queue and loss counts. |
| `serial baud 115200` | Explicitly reconfigure an available port for 8-N-1 while detached. SCIF rejects conflicts with a serial loader or SPI. |
| `serial tx`, `serial duplex`, `serial off` | Mirror output, additionally accept trusted input, or detach and drop queued bytes. |

Device slots use ports A–D and units 0–5. Check the slot on the Maple
page immediately before a test. A successful request records driver
acceptance. Verify the visible or physical result on the device. Trap bits
are 1 inexact, 2 underflow, 4 overflow, 8 divide by zero and 16 invalid.
Mask zero disables all traps. Detaching restores the pre-command trap
mask. It leaves the LCD contents and explicit SCIF configuration in place.

Call `kosh_serial_poll(shell)` while `kosh_serial_attached(shell)` is
non-NULL. Each call attempts up to 32 bytes per direction without waiting
for FIFO space. Output beyond the 1024-byte queue is counted and dropped.
If the driver reports a new transport fault during input, polling disables
duplex before dispatching the line. Resynchronize the port before attaching
again. Duplex gives a trusted attached host access to the registered
commands. For mirroring alone, use `kosh_serial_attach(shell, &bridge, false)`
from [console.h](include/console.h) without registering development commands.

## Command contexts

The standalone shell and dropdown use the same [command parser](include/command.h).
It accepts up to 255 bytes and 20 words, including quoted words, empty
arguments and backslash escapes. It has no pipelines or shell expansion.
Standalone `kosh_builtin_add` now copies names and help text and rejects
duplicates. Remove a previous registration before replacing it.

Borrow the dropdown registry with `kosh_console_context` or create an
independent one with `kosh_context_create` for a custom output sink.
Register with `kosh_command_register` and dispatch with `kosh_execute_line`.
The registry copies names and help strings. Keep application data live
through removal and callback return. Copy arguments before deferring work.
A handler runs synchronously on the caller and can unregister itself.
Recursive execution and destruction during dispatch fail with EBUSY.

Serialize operations on the application thread. Unbind any output sink and
destroy the dropdown with `kosh_console_destroy`. Destroy an independent
context with `kosh_context_destroy`. Neither starts a thread. See
[Signal Lab](../../examples/dreamcast/conio/desktop/) for the complete loop.

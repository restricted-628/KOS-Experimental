# libKUI — KallistiOS UI

[Copy the settings panel example](../../examples/dreamcast/drop-in/settings/main.c) · [Build and run](../../examples/dreamcast/drop-in/README.md)

Use KUI for in-game tools, menus and live parameter editing. The
application owns every window, control and value. The UI records their order,
focus and pointer capture. It has no worker or private frame loop.

The active window has a colored title stripe. Set `window.accent` to an
opaque ARGB color for the stripe, selection marker and keyboard focus.
Zero selects the default teal. The title actions, resize grip and cursor
use the Conio canvas atlas. No separate theme assets are required.

Build the GUI with `gmake -C addons/libconio` and `gmake -C addons/libKUI`.
Build `addons/libkosh` only when you need the console. Each can run on
its own using the shared Conio editor and drawing API.

| Use | Include | Link |
| --- | --- | --- |
| Graphical menus and inspectors | [dc/kui.h](../include/dc/kui.h) | `-lKUI -lconio` |
| Drop-down command console | [kosh/console.h](../libkosh/include/console.h) | `-lkosh -lconio` |
| Both with shared input handling | [dc/kui_kosh.h](../include/dc/kui_kosh.h) | `-lKUI -lkosh -lconio` |

## Put a panel over a game

```c
#include <dc/kui.h>

static kui_context_t ui;
static kui_control_t controls[] = {
    {KUI_LABEL,  {12, 8, 176, 16}, .text="Speed"},
    {KUI_SLIDER, {12,28, 176, 20}, .value=4, .min=1, .max=12},
    {KUI_CHECK,  {12,56, 176, 20}, .text="Freeze"}
};
static kui_window_t panel = {
    .title="Transport", .rect={24,48,200,116},
    .controls=controls, .count=3, .closable=true
};

int open_panel(void) {
    if(kui_init(&ui, 640, 480) < 0) return -1;
    return kui_show(&ui, &panel);
}
```

Give each window and its control array stable storage through dismissal.
Control rectangles start at the upper left of the client area, below the
26-pixel title bar. Keep controls within the client rectangle. A window can
be dragged by its title unless `fixed` is set. Showing it again raises it.
Set `modal` for a dialog that blocks input to windows underneath it.
Set `resizable` on windows at least 116×38 pixels. The minus and plus
buttons minimize and maximize. The equals button restores the window.
Drag the lower right corner to resize. Leave 12 pixels clear for the
grip. A `KUI_RESIZED` event lets the application adjust its layout.
Existing controls set the minimum bounds. `kui_find` returns the topmost
window matching a title. `kui_window_state` changes its state from code.

1. Pass each key to `kui_key` and absolute pointer coordinates, held state
   and wheel movement to `kui_pointer`. Handle returned events immediately.
   The value is already updated when a control returns `KUI_CHANGE`.
   Buttons and menu choices return `KUI_ACTIVATE`. A close action removes
   the window and returns `KUI_CLOSED`. `kui_dismiss` also releases capture.
2. Use Tab or Shift+Tab for controls and F6 for the next window. Arrow keys
   adjust values, Enter activates, and Escape closes a closable window.
   Call `kui_cancel` to release any drag when another input owner takes over.
3. Submit `kui_draw(&ui, canvas)` in the [Conio canvas](../libconio/README.md#drawing-in-an-application-scene)
   pass. Drawing reads the current values. A custom paint callback may submit
   drawing commands. Keep simulation, input and window changes outside it.

For a [Maple keyboard and mouse](../libconio/README.md#maple-keyboard-and-mouse),
include `<conio/maple.h>` and poll Conio once per update. A standalone panel can use this loop with
an application event handler named `action`.

```c
static conio_maple_t devices;
conio_maple_frame_t frame;
conio_maple_poll(&devices, &frame);
if(frame.cancel) kui_cancel(&ui);
for(unsigned i = 0; i < frame.count; ++i)
    action(kui_key(&ui, frame.keys[i]));
if(frame.back) action(kui_key(&ui, CONIO_KEY_ESCAPE));
action(kui_pointer(&ui, ui.x + frame.dx, ui.y + frame.dy,
                   frame.down, frame.wheel));
```

## Pair KUI with KOSH

[Signal Lab](../../examples/dreamcast/conio/desktop/desktop.c) gives a
slider and a `speed` command access to the same application value.
Register commands explicitly on the [KOSH console](../libkosh/README.md#in-game-dropdown).
Keep menu state, settings and game logic in the application.

The optional `<dc/kui_kosh.h>` helpers use your existing objects. They
create no extra context, worker or frame loop.

1. Route translated keys through `kui_kosh_key(&ui, shell, key)`. For a
   controller shortcut call `kui_kosh_show(&ui, shell, open)`. Opening
   KOSH cancels dragging and keeps the focused field for your return.
2. Feed `kui_kosh_pointer(&ui, shell, x, y, down, wheel)` every update,
   including while the console is open. It tracks held buttons and sends
   the wheel to scrollback. Process returned KUI events as usual.
3. Call `kosh_console_update(shell, elapsed_ms)` once per tick. In the
   open canvas, call `kui_kosh_draw(&ui, shell, canvas)` to draw windows
   first and the console on top, including during its closing slide.
   The application still submits one scene and binds its render ticket.

## Controls

| Kind | Application data |
| --- | --- |
| `KUI_LABEL`, `KUI_BUTTON`, `KUI_CHECK` | Borrowed `text` and a zero or one `value` for checkboxes |
| `KUI_EDIT` | A zeroed `conio_edit_t` or one initialized by `conio_edit_set`. Enter commits the field. |
| `KUI_SLIDER`, `KUI_SPIN`, `KUI_PROGRESS` | Inclusive integer `min < max` within −32768 to 32767. Keep `value` in range. Progress is read-only. |
| `KUI_LIST`, `KUI_MENU` | Borrowed array of strings and positive `count`. Each visible row uses 20 pixels. A click selects and activates. Arrows change the selection, and the wheel or right-hand scroll track changes the viewport. |
| `KUI_SWATCH` | Packed ARGB `color`. |
| `KUI_SCROLL` | Vertical when taller than wide. Set the integer range, `step` and `page`. Drag the thumb, click the track or use the wheel. |
| `KUI_PLOT` | Zero a `kui_plot_t` and append heights from 0 to 255 with `kui_plot_push`. Keeps 96 samples. |
| `KUI_IMAGE` | A prepared [Conio image](../libconio/README.md#texture-previews). Set `fit` for aspect-preserving expansion. |
| `KUI_TEXT` | Scrollable text rows. Use `kui_log_init` and `kui_log_printf` for a rolling log. |
| `KUI_PANEL` | Parent for clipped children with optional flow, background `color` and scrolling. |
| `KUI_CUSTOM` | Supply `paint(canvas, rect, data)`. The rectangle is absolute and the current clip includes all ancestors. |

For a panel at index 0, set each child's `parent = 1`. Zero means the
window. Parents must precede children. A path can contain eight controls
including the leaf. Child rectangles use local coordinates. In `KUI_ROW`
or `KUI_COLUMN` flow, each visible sibling adds its width or height and
the panel's `gap`. Use a zero offset on that axis for regular spacing.
Set `content_width` and `content_height` to the full logical size. The wheel
scrolls vertically first, or horizontally when only width overflows.
Keyboard focus scrolls into view. Code can set `scroll_x` and `scroll_y`.

Set `anchors` to `KUI_ANCHOR_RIGHT` or `KUI_ANCHOR_BOTTOM` to move with an
edge. Use `KUI_STRETCH_X` or `KUI_STRETCH_Y` to grow instead. Stretching
on a flow axis or vertically stretching a list is unsupported. A nonzero
`radio_group` makes checks mutually exclusive within their parent.
For a bitmap button, set `image` with optional `text`. To change the
pointer, call `kui_cursor` with an image, size and hotspot.

For nested menus give `submenus` one entry per item. Use NULL for a leaf.
Right, Enter or a click opens the child. Left or Escape returns one level.
On a leaf activation dismiss the root to remove the entire chain.

Set `font` on labels to `KUI_FONT_SMALL`, `KUI_FONT_NORMAL` or
`KUI_FONT_LARGE` for 6×12, 8×16 or 12×24 cells. Use `hidden` to omit a
control from display and input. Use `disabled` to exclude a control from navigation and activation. Fields
are single-line ASCII. Set the window accent to a packed ARGB color or use
zero for the default. All dimensions are in framebuffer pixels.

## Modal forms

Include [dc/kui_dialog.h](../include/dc/kui_dialog.h). Keep a
`kui_dialog_t` alive and open it with `kui_confirm`, `kui_properties`
or `kui_color_picker`. Forward every event to `kui_dialog_event`.
On `KUI_ACCEPTED` read the copied values with `kui_dialog_value` or
`kui_dialog_color`. Escape, the close button and Cancel return
`KUI_CANCELLED`. The game decides when to commit changes. Forms need
320 pixels of width. The property form fits up to eight rows and needs
80 plus 30 pixels per row in height.

## Diagnostic panels

Include [dc/kui_inspector.h](../include/dc/kui_inspector.h). Initialize
once with `kui_inspector_init(&panel, assets, count)`. Use `NULL, 0`
without textures. Call `kui_inspector_show(&ui, &panel, KUI_TIMING)`
on a display of at least 496×288, then `kui_inspector_update(&panel)`
once per visible frame after input and before drawing. Use the list
to switch pages. On Textures select an asset, mip level and palette bank.
Zoom ranges from 1 to 16 times the fitted image. Large mip levels start
at native size to avoid sampling the next smaller level. Pan values are percentages
of the available movement. A value of 50 centers that axis. The optional
`palette` field borrows 1024 ARGB8888 entries for the bank swatches. Supply
`tiny_mip` for CPU previews below 8×8. Without it the panel still reports
dimensions, encoded size and offset. The viewer never changes palette
registers. Keep registered surfaces and their palettes valid through the
last scene using them.

Maple port zero samples the first device of each type. Ports 1–4 select
A–D, with unit zero for the main device. Heap samples the allocator when
visible. Checkpoint resets the graph and baseline. Hold freezes sampling.
The peak is the largest observed usage since the checkpoint. A positive
delta can include allocator overhead and allocations by other threads.

The system page reads thread and floating-point status, frame counts
and free VRAM. Timing graphs frame duration, with missing measurements
identified. Maple samples devices without consuming keyboard input.
On Threads, select an ordinary thread (THD) for its main and child fibers,
their states and stack capacities in bytes. Select the Service Executor
(EXEC) for its registered services, waits, pending work and mailbox use.
The two page controls move through threads and the selected thread’s
children independently. A missing thread or retiring executor may disappear
between samples. The panel holds no borrowed scheduler pointers.

Markers reports the current KOS fiber and plots named, colored intervals
supplied by `kui_inspector_mark`. Keep marker names alive until replaced.
The inspector installs no scheduler, interrupt or exception handlers.

## Timeline

Build the SDK with `gmake KOS_TRACE=1` and relink the application for
automatic events. A plain `gmake` restores the default kernel. Relink again
to remove those probes. Both builds support explicit `kos_trace_mark(tag)`.
The timeline records switches into threads and fibers, dispatched VBlank,
Maple and PVR interrupts, and user tags. It enables no additional IRQ
sources. Times are observation times in microseconds. A missing event
does not establish that the device was idle. Fiber identities are opaque
addresses that may be reused after retirement.

Include [dc/kui_timeline.h](../include/dc/kui_timeline.h). Call
`kos_trace_start(&trace, events, capacity)` with a private event array.
One owner may record at a time. Then call `kui_timeline_init(&view, &trace)`
and `kui_show(&ui, &view.window)`. The viewer snapshots up to 192 recent
records, oldest first. Hold freezes the view while recording continues.
Span sets the visible time interval. Events back selects an older event
for the detail line. A new snapshot can be empty if the writer overtook
the reader. Use a larger ring or reduce marker frequency in that case.
Dismiss the window and call `kos_trace_stop(&trace)` before releasing
storage. Closing the window alone keeps capture active.

Run `gmake -C tests/console-ui-test test` on the host to check the editor,
command context, focus, capture, scrollback and drawing calls. Use the
Dreamcast example to exercise actual PVR and input integration.

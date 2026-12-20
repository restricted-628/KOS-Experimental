# libKUI — KallistiOS UI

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
   pass. Drawing reads the current values without dispatching application
   code or advancing the simulation.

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
to switch pages. On Textures, select an asset by index.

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

Run `gmake -C tests/console-ui-test test` on the host to check the editor,
command context, focus, capture, scrollback and drawing calls. Use the
Dreamcast example to exercise actual PVR and input integration.

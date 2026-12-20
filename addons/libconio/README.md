# Conio addon

Editable in-tree source from [KallistiOS/libconio](https://github.com/KallistiOS/libconio),
commit `36c234b93c6ba44b58417c18b45828ec62b4d1c2`. Upstream history remains
available in that repository; this is a source snapshot, not a history merge.
Original author notices are retained. License: [KOS License](../../doc/license/LICENSE.KOS),
as identified by the KallistiOS kos-ports libconio recipe.

The fork builds Conio alongside Kosh. Local changes adapt the build to this tree: no writes into kos-ports,
relative public-header routing, dependency files, the configured KOS C standard,
and additive Dreamcast graphics flags rather than replacing caller CFLAGS.

After loading this checkout's KOS environment:

```sh
make -C addons/libconio
```

Headers are exposed as `<conio/conio.h>`, `<conio/draw.h>` and `<conio/input.h>`
through `addons/include/conio`. Link `-lconio`; the archive is built into
`addons/lib/dreamcast`. This uses the normal addon build and is not automatically
linked or initialized by the kernel. The fork's addon include/library paths
precede kos-ports; do not override them with another Conio installation.

Existing consumers include `examples/dreamcast/conio/basic` and `conio_dbgio`.
Build/link success is not proof of input, drawing or shutdown behavior on hardware.
Keep functional changes separate from this baseline import and record upstream
comparison revisions when updating the source.

## Drawing in an application scene

Include `<conio/canvas.h>`. Create one canvas for the target dimensions
after PVR initialization. It builds an immutable 32 KiB texture from the KOS
8×16 ASCII minifont. Classic standalone Conio uses the 12×24 Dreamcast
BIOS font. The in-game KOSH dropdown and KUI share the minifont atlas.
Eight 16×16 icons occupy the unused first row. `conio_icon` draws one icon
and `conio_gradient` shades a rectangle vertically using vertex colors.
Each uses one quad and the same texture header as text and solid fills.
The game owns input, list boundaries, the scene and the frame budget.

1. After the game geometry, call `conio_canvas_begin(canvas, z)` inside the
   open translucent polygon list. Use positive depth above game geometry.
   The [example](../../examples/dreamcast/conio/desktop/desktop.c) uses
   presorted translucency. Keep other polygon headers outside the canvas pass.
2. Draw boxes, text, [windows](../libKUI/README.md) and the [KOSH
   dropdown](../libkosh/README.md#in-game-dropdown). Coordinates are pixels.
   Each non-space glyph or box costs four vertices. Check
   `conio_canvas_status` for submission errors.
3. After a successful begin, finish the list and call
   `pvr_scene_finish_tracked`, including after partial drawing errors. Bind
   the resulting ticket with `conio_canvas_bind` before the next begin.
   Up to four outstanding tickets are retained. A failed finish leaves the
   atlas pinned. Never invent a ticket or free the atlas on a timeout.
4. Wait for COMPLETE on the last use and call `conio_canvas_destroy` before
   PVR shutdown. It retains resources on an unbound use, incomplete render
   or query error. Retry after the dependency retires.

## Texture previews

Include `<conio/image.h>` and call
`conio_image_init(&image, &surface, palette_bank)` after upload completes.
Use bank zero for non-indexed textures. The image borrows a bound
power-of-two PVR surface, 8 through 1024 pixels per side. Compact VQ uses
the descriptor's sampling address. Draw with
`conio_image_draw(canvas, rect, &image, true)` to preserve aspect.
The canvas restores its own header for subsequent text. Keep storage,
palette banks and any shared stride stable through completion of every
scene that used the image. Prepare a new image after relocating a texture.

Use `conio_text_size` to scale the built-in font to custom cell dimensions.

Use `conio_image_view(&view, &image, level, bank)` to prepare a borrowed
view of an existing mip chain. The selected level becomes the top of
the chain and must be at least 8×8. Smaller levels require a separate
CPU preview. No texture data is copied. Use `conio_canvas_font(canvas, sheet)`
for a borrowed 16-column, 8-row ASCII sheet. Pass NULL to restore the
built-in font. The same texture lifetime rules apply to fonts and cursors.

`conio_clip(canvas, rect)` replaces the absolute pixel clip and returns
the previous rectangle. Save it and restore it after custom drawing.
Clipping adjusts texture coordinates. Canvas begin resets to full bounds.

## Maple keyboard and mouse

Include `<conio/maple.h>` and keep one zero-initialized `conio_maple_t`
per game input loop. Each update, call `conio_maple_poll(&devices, &frame)`
with a `conio_maple_frame_t`. It polls the first keyboard and first mouse
independently, including devices connected after launch. Neither is required.
Use one consumer of the keyboard queue. Do not also run the terminal reader.

- Dispatch `frame.keys[0..count)` in order. Translation uses the keyboard
  region, modifiers and LEDs. The canvas and text editor support ASCII.
- Add `dx` and `dy` to the pointer coordinates. Forward `down` and `wheel`
  every frame. Set `devices.speed` to 1–800 percent. Zero selects 100
  percent. Fractional motion carries to the next sample. Relative movement and wheel deltas are reported once per
  observed sample. At low update rates intermediate samples may be missed.
- On `cancel`, release pointer capture before forwarding button state.
  A disconnected mouse must not activate the control it was holding.
  `back` signals a right-button press. Signal Lab maps it to Escape.

If the game already owns the keyboard queue, use
`conio_translate_key(kbd_queue_pop(dev, false), info.region)` with
the region from `kbd_get_info`. It distinguishes a printable letter from a
nonprinting scan code with the same numeric value.

## Redirecting text output

For an optional text sink, bind `conio_output_bind(kosh_console_output, shell)`
on the game thread. This routes `conio_putch`, `conio_putstr` and
`conio_printf` without creating a terminal worker. Do not start `conio_init`
while bound. Unbind the same pair before destroying the shell. Formatted
output is limited to 511 bytes per call and returns the full requested length.

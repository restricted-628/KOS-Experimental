# Signal Lab

KUI owns the two control panels and the modal color menu. KOSH owns the
command prompt and scrollback. The [optional integration header](../../../../addons/include/dc/kui_kosh.h)
routes input and draws both on the same Conio canvas.

Build the fork and run `gmake -C examples/dreamcast/conio/desktop` with its
environment loaded. Launch `desktop.elf`. The trace is generated visually
using SH4ZAM. It produces no sound.

The first Maple keyboard and mouse work alongside the controller. You
can connect them after launch. Click the name field to edit it. Typing
while KOSH is open goes to the command line. F12 exits without a pad.

| Action | Keyboard or mouse | Dreamcast pad |
| --- | --- | --- |
| Open inspector | F1 or Tools | Select Tools |
| Open or hide KOSH | Backtick or tilde | Y |
| Move and select | Mouse and left button | Analog stick and A |
| Drag a window | Hold the title bar | Hold A on the title bar |
| Navigate | F6 switches windows, Tab and Shift+Tab select controls | X selects the next control |
| Adjust | Arrow keys | D-pad |
| Dismiss console or dialog | Escape or right click | B |
| Exit the demo | F12 | Start |

Open the console and enter `speed 8`, `freeze`, `name "Channel 02"` or
`status`. The slider, checkbox and text field reflect those changes. Try
`spe` followed by Tab to complete the command. Up and Down recall previous
commands. Enter or A runs the line. Page Up, Page Down and the mouse wheel
scroll the log. While KOSH is open, pad X runs `freeze`.

Select **Tools** for the inspector, ARGB editor, properties or reset
confirmation. Properties changes the rate, waveform index and mouse speed.
Apply commits the displayed settings. Cancel preserves the original values.

Enter `workers on`, then `inspect threads` (also `inspect fibers`). Select
the EXEC row to see two periodic services on the game’s single executor.
Select a THD row to see that thread’s own fibers. Use `status` to check
the pulse counts and `workers off` to join the executor. The demo starts
with these services disabled.

Try `inspect timing`, `inspect system`, `inspect textures`, `inspect maple`
or `inspect markers`. The demo generates the RGB565 grid. The Markers
plot includes frame waits and caps update intervals at 250 ms.

Choose a waveform and click **Color...** to open a modal picker. To get
back to the original signal, select **Reset** or enter `reset` in KOSH.
See [desktop.c](desktop.c) for input routing and tracked scene cleanup.

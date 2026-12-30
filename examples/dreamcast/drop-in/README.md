# Drop-in examples

Choose a task and copy its source files into a new project. From the configured SDK root, this creates two ready-to-edit projects with their SH-4 executables.

```sh
python3 examples/check.py --out ../my-games settings asset-pack
```

For temporary builds, use `"$KOS_MAKE" check-games`. To build in place, use `"$KOS_MAKE" -C examples drop-in`. See [component selection](../../../doc/manual/projects.md) to combine features. The build checks require no external ports or disc images. Use the `run` target only with a configured loader.

| Task | What to try | What to keep in your game |
| --- | --- | --- |
| [Disc texture](pvm-disc/main.c) | Run `"$KOS_MAKE" disc` with mkdcdisc installed. Boot the CDI and look for a four-color square. | Bind a native surface with room for the full DMA range. Submit the texture after the synchronous read succeeds. Release it after display. |
| [Voice bank](voice-bank/main.c) | Expect 2,000 mono samples at 22,050 Hz. The input is silent. | Read an ACX member by ID, decode AHX in 96-sample blocks and send only the valid samples to your mixer. |
| [Driver frame](pvr-frame/main.c) | A shaded triangle stays on screen for three seconds. | Compile the header once. Supply draw callbacks for the direct polygon lists you use. Wait for DISPLAYED only when presentation matters. |
| [Graphics stack](graphics/main.c) | A gold marker moves across a blue render texture. | Use libOVL for palette setup, HACC for the offscreen pass, SH4DER and SH4ZAM for the marker, and the PVR driver for presentation. Keep the texture resident until the ticket retires. |
| [Lit model](chunk-model/main.c) | A faceted gem turns for ten seconds. The Makefile converts the OBJ on the host. | Open the model once. Reuse the drawer, change the world matrix each frame. Set the camera, lights or textures when needed. |
| [Asset archive](asset-pack/main.c) | Change start.txt and rebuild. Check the new prompt in the console. | Keep the pack order and IDs together. The archive borrows its data for as long as the game reads members. |
| [Code overlay](overlay/main.c) | The console should show scores of 100 and 300. The Makefile refreshes libOVL and uses Python 3 to pack the member. | Keep the slot and shared data resident. Call the loaded member by identity. Replace it only between calls. |
| [Display settings](settings/main.c) | On port A, tap Left or Right to change the blue background. START exits. | Keep the controls alive while shown. Draw in your translucent list, bind the scene ticket, then wait for completion before destroying the canvas. |
| [Local players](local-players/main.c) | Press START on either pad to join, A to toggle ready, B + START to exit. Reconnect on the same port to reclaim the slot. | Poll once per tick. Index game state by player slot, not controller port. |
| [Menu sound](menu-sound/main.c) | On port A, press A for a click. START exits. | Replace the generated pulse with resident mono PCM16. Keep one stream owner, mix in frames and return bytes. For a single hardware voice without software mixing, use [sfxbuf](../sound/sfxbuf/). |
| [Compressed save](save-payload/main.c) | The loader console should report 1,025 restored bytes and one VMU block for the sample data. No VMU is written. | Replace the versioned bytes and app ID. Keep the built image alive until [VMUFS](../../../doc/manual/devices.md#read-and-replace-a-save) has finished with it. Budget replacement space separately. |

Already have a main loop? Copy only the relevant setup, update and cleanup.
Reuse your existing PVR scene, controller snapshot and audio owner instead
of starting a second one. The [add-on catalog](../../../addons/readme.md)
lists the link dependencies and larger projects.

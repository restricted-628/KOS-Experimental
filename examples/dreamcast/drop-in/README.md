# Drop-in examples

Each folder is a standalone Dreamcast program. Copy `main.c` and
`Makefile` into an empty directory. Include `gem.obj` for the model
or `bonus.c` for the overlay. No ports or disc image required.

With the [SDK built and environment loaded](../../../doc/manual/system.md#first-build),
try this from the SDK root:

```sh
mkdir my-menu
cp examples/dreamcast/drop-in/settings/{main.c,Makefile} my-menu/
gmake -C my-menu
```

Load `my-menu/settings.elf`, or use `gmake -C my-menu run` with a configured
loader. To build them all in place, run `gmake -C examples drop-in`.

| Task | What to try | What to keep in your game |
| --- | --- | --- |
| [Driver frame](pvr-frame/main.c) | A shaded triangle stays on screen for three seconds. | Compile the header once. Supply draw callbacks for the direct polygon lists you use; wait for DISPLAYED only when presentation matters. |
| [Lit model](chunk-model/main.c) | A faceted gem turns for ten seconds. The Makefile converts the OBJ on the host. | Open the model once. Reuse the drawer, change the world matrix each frame. Set the camera, lights or textures when needed. |
| [Code overlay](overlay/main.c) | The console should show scores of 100 and 300. The Makefile builds libOVL if missing and uses Python 3 to pack the member. | Keep the slot and shared data resident. Call the loaded member by identity; replace it only between calls. |
| [Display settings](settings/main.c) | On port A, tap Left or Right to change the blue background. START exits. | Keep the controls alive while shown. Draw in your translucent list, bind the scene ticket, then wait for completion before destroying the canvas. |
| [Local players](local-players/main.c) | Press START on either pad to join, A to toggle ready, B + START to exit. Reconnect on the same port to reclaim the slot. | Poll once per tick. Index game state by player slot, not controller port. |
| [Menu sound](menu-sound/main.c) | On port A, press A for a click. START exits. | Replace the generated pulse with resident mono PCM16. Keep one stream owner, mix in frames and return bytes. For a single hardware voice without software mixing, use [sfxbuf](../sound/sfxbuf/). |
| [Compressed save](save-payload/main.c) | The loader console should report 1,025 restored bytes and one VMU block for the sample data. No VMU is written. | Replace the versioned bytes and app ID. Keep the built image alive until [VMUFS](../../../doc/manual/devices.md#read-and-replace-a-save) has finished with it. Budget replacement space separately. |

Already have a main loop? Copy only the relevant setup, update and cleanup.
Reuse your existing PVR scene, controller snapshot and audio owner instead
of starting a second one. The [add-on catalog](../../../addons/readme.md)
lists the link dependencies and larger projects.

# libMP for Dreamcast multiplayer

[Copy the two-player lobby example](../../examples/dreamcast/drop-in/local-players/main.c) · [Build and run](../../examples/dreamcast/drop-in/README.md)

[Public API](../include/kos/multiplayer.h) · [Beacon Run source](../../examples/dreamcast/multiplayer/beacon.c) · [Controller snapshots](../../doc/manual/devices.md) · [Network setup](../../doc/manual/network.md)

Use **libMP** to give a game up to four stable player slots. Players can
share a console, play across two consoles, or use a mix of pads and generated
input. Use [lockstep](#two-console-lan-play) for the simplest LAN loop or
[rollback](#rollback-for-latency-sensitive-games) to play through short delays.
See [checkpoint recovery](#detecting-and-repairing-desyncs) and [saved replays](#saving-and-playing-a-replay).
One game thread owns the session and decides when to advance the game.

## Play the example

After sourcing the KOS environment, run these commands from the SDK root.

```sh
gmake -C addons/libMP
gmake -C examples/dreamcast/multiplayer
gmake -C examples/dreamcast/multiplayer lan
```

| Build | Where to run it |
| --- | --- |
| `beacon.elf` | One console, up to four players. No network setup. |
| `beacon-host.elf` | First console on a trusted IPv4 LAN, players 1 and 2 |
| `beacon-guest.elf` | Second console on that LAN, players 3 and 4 |
| `beacon-rollback-host.elf` and `beacon-rollback-guest.elf` | [Optional rollback builds](#rollback-for-latency-sensitive-games) for the same seats |

Start both LAN builds within 30 seconds of each other. After pairing, press
**Start** on each controller to join. Use the stick or D-pad to reach the
gold beacon. Tap **A** to dash when your meter fills. **X** adds a bot to a
free local slot and **Y** removes one. Hold **B + Start** to quit. Each
console can supply one or two players, including bots. An unplugged pad
keeps its score and shows **AWAY** until a pad returns to the same port.

## Put it in a game

Include `<kos/multiplayer.h>` and link `-lMP` after the game objects.
The normal Dreamcast addon build finds the library. The local path allocates
no heap memory, starts no services and requires no network initialization.

```c
#include <kos.h>
#include <kos/multiplayer.h>

static mp_session_t match;

void start_game(void) {
    mp_init(&match, MP_PLAYERS);
}

void game_tick(void) {
    mp_poll(&match);
    for(unsigned i = 0; i < match.limit; ++i) {
        const mp_player_t *p = &match.frame.players[i];
        if(!p->connected)
            continue;
        move_player(i, p->pad.joyx, p->pad.joyy);
        if(p->pressed & CONT_A)
            jump(i);
    }
}
```

The game supplies `move_player` and `jump`. Use `pad.buttons` for held input,
`pressed` for new presses and `released` for releases. Axes run from −128 to
127 and triggers from 0 to 255. Each tick samples the latest controller
state. A press and release entirely between samples can be missed.

| Game task | Call or field |
| --- | --- |
| Change who can join | Set `match.join_button` to a button mask. Any newly pressed bit joins. Set zero for manual assignment. |
| Assign port C | `int slot = mp_join(&match, MP_LOCAL, 2);` returns the lowest free slot or −1. |
| Handle a disconnect | Input goes neutral and held buttons release once. Check `source != MP_EMPTY` for a reserved slot, including a missing pad. |
| Move or free a seat | `mp_rebind(&match, slot, port)` transfers a local seat to an unused port. `mp_leave(&match, slot)` frees it. Other indices stay fixed. |
| Associate a VMU or rumble pack | For `MP_LOCAL`, use `port` to look up accessories on that Maple connector. Recheck devices before use. |
| Add a bot or replay | Use `mp_join` with `MP_BOT` or `MP_REPLAY` and `MP_NO_PORT`. Call `mp_submit` with a pad after polling. NULL disconnects. An omitted update holds the last state. |
| Use another input transport | Claim `MP_REMOTE` and submit decoded pads, or replace `mp_poll` with `mp_begin` and one `mp_port_input` per physical port. |
| Record input | Copy a frame by value or [record a portable replay](#saving-and-playing-a-replay). |
| Split the screen | `mp_viewport(view, count, width, height, &rect)` partitions pixels among 1–4 views. Pass consecutive view ordinals even when seats are vacant. |

Two views stack vertically. Three share the top half and give the third player
the full bottom half. Four form a grid. The game sets each camera and clip.
See the [PVR techniques example](../../examples/dreamcast/pvr/techniques/).

## Two-console LAN play

Enable `KOS_INIT_FLAGS(INIT_DEFAULT | INIT_NET);` in the network build.
Initialize the local session with one or two slots. Both games use the same
UDP port and nonzero game/version ID. Each side supplies a fresh nonzero
32-bit nonce for each new match to distinguish stale datagrams.

```c
mp_lan_t *peer = hosting ? mp_lan_host(30246, game_id, nonce)
                         : mp_lan_join(NULL, 30246, game_id, nonce);
```

Check for NULL. The guest discovers the first matching host using IPv4
broadcast. Pass a numeric IPv4 address instead of NULL to choose a host
directly. Use this on a trusted LAN. The protocol provides no authentication,
Internet matchmaking or NAT traversal.

1. Call `mp_poll` once, then submit any bots or other inputs for this tick.
2. Call `mp_lan_step(peer, &match, timer_ms_gettime64(), &frame)` with a
   separate `mp_frame_t frame`. The first call freezes the local contribution.
   While the result is zero, keep pumping with updated time and let other
   work run. Leave the simulation and the frozen input alone.
3. On 1, advance exactly once using `frame`, then return to step 1. Both peers
   must continue pumping even when one has already completed a tick. The host
   always owns indices 0–1 and the guest 2–3. Simulate from the same initial
   state, shared tick, pad values and connection flags. The source and port
   fields describe each console's perspective and differ between peers.
4. On −1, inspect `errno` and end the match. Call `mp_lan_close` on exit
   before network shutdown. Start a new match with fresh nonces to reconnect.

This is input lockstep. A slow peer stalls the simulation. Each 64-byte UDP
payload carries the current and previous tick, so one missed update can be
recovered from the next. Pending input retries every 40 ms. Discovery times
out after 30 seconds and an established tick after 5 seconds without progress.
The game owns world state, pause policy, randomness and any replay storage.

## Rollback for latency-sensitive games

Run `gmake -C examples/dreamcast/multiplayer rollback`. Pair
`beacon-rollback-host.elf` with `beacon-rollback-guest.elf`. Both use a four-tick
window. The HUD shows how many ticks are speculative (`+`) and the last four
digits of the restore count (`R`). Try a small window first. A longer window
absorbs more delay and raises the worst-case cost of replay.

Start with a fresh `mp_lan_host` or `mp_lan_join` endpoint. Use the same
game/version ID, simulation rules and window on both ends. Discovery ignores
a different mode or window, even when packet sizes coincide.

```c
mp_rollback_config_t cfg = {
    .state = &world, .state_bytes = sizeof(world), .window = 4,
    .simulate = simulate_tick, .confirmed = play_effects, .context = &audio
};
mp_rollback_t *match = mp_rollback_open(peer, &cfg);
if(!match) {
    mp_lan_close(peer);
    return -1;
}
```

On success the match owns the endpoint. Finish with `mp_rollback_close(match)`.
Keep the state and callback context alive through close.

- **Simulation** — Keep all mutable simulation data in one copyable block,
  including the random generator. Pointers to mutable data outside the block
  cannot be restored. `simulate_tick(void *state, const mp_frame_t *input)`
  must produce the same result every time. Sample controls, run bots and
  read clocks outside it. The library retains the original local inputs.
- **Effects** — The optional `play_effects(void *context, const mp_frame_t *input)`
  runs once per locally confirmed tick, in order. Use it for rumble, audio
  and replay recording. If effects depend on simulation results, regenerate a
  per-tick event list during simulation and consume it by tick on confirmation.
  The live world may already be ahead. Copy any input you retain. Both
  callbacks run inline and must not call back into the match.
- **Game loop** — Sample the local session once. Call
  `mp_rollback_step(match, &local, timer_ms_gettime64(), &frame)` until it
  returns 1, yielding between retries. On 0 the local sample remains pending.
  On −1 end the match and close it. A successful step already ran the
  simulation. Render the resulting world once. Pass NULL instead of `&local`
  to receive corrections and retry the latest packet without advancing.
  Continue servicing both peers while draining the last inputs.

When a pad update is missing, the library holds its last state. Once a real
input differs, it restores the state before the first incorrect prediction,
recomputes button edges and simulates back to the present. Confirmed frames
never roll back. `mp_rollback_stats` reports the current tick, locally confirmed
tick and number of restores. Local confirmation means both inputs are known
here. It does not acknowledge delivery at the other console.

The window is 1–8 ticks. Opening allocates one history block with fixed
bookkeeping plus `window * state_bytes` for snapshots. No allocation occurs
in the simulation loop. A packet carries twice the window of inputs to cover
both consoles advancing between deliveries. Its UDP payload is
`20 + 44 * window` bytes. At the limit, simulation waits for the peer.
Five seconds without new peer input ends an established match. Paused games
should keep exchanging ticks with a shared pause state.

## Detecting and repairing desyncs

Both Beacon Run LAN builds check the world every 300 ticks. Choose the same
checkpoint schedule on both consoles and change the game/version ID when
that schedule or state format changes. This is a synchronization point.
Both games wait briefly for delivery, including in rollback mode.

1. Stop advancing at the chosen tick. In rollback, call `mp_rollback_step`
   with NULL local input until `confirmed == tick`. Let the corrections finish
   before saving the world.
2. Encode the same fields in the same order into a writable scratch buffer.
   Include deterministic timers and random state. Exclude addresses, padding,
   local device IDs and audiovisual state. Use the same byte count on both
   sides. Beacon Run uses a fixed layout of 18 integers on two SH-4 systems.
3. Call `mp_lan_checkpoint(link, scratch, size, timer_ms_gettime64())` or
   `mp_rollback_checkpoint(match, scratch, size, timer_ms_gettime64())`.
   While it returns `MP_CHECK_PENDING`, yield and retry with the same buffer.
   Keep servicing both peers until each finishes. Normal steps return `EBUSY`
   during the check.
4. On `MP_CHECK_MATCH`, continue. On `MP_CHECK_REPAIRED`, the guest has a
   CRC-verified copy of the host checkpoint. Validate all ranges and references
   before restoring it. On transfer failure discard scratch and close the
   match. A guest can receive a partial image before a failure.

The host sends a CRC-32 first. On a mismatch the guest requests 320-byte
pieces in order. A missed request or reply retries after 40 ms. A transfer
fails after five seconds without progress. One request is in flight at a
time, so keep the checkpoint small. Both sides still need to run the game
loop after a checkpoint to answer late retries. This recovers state during a
live match. Reconnecting after a lost session requires a new match.

## Saving and playing a replay

Build `gmake -C examples/dreamcast/multiplayer replay` after building
`addons/libLZ4`. Start `beacon-replay.elf` and press **Start** to record.
Play up to 1,200 ticks or press **B + Start** to finish early. The example
saves `/ram/beacon.mpl`, loads it, replays the round and checks the final
world. The file lasts until shutdown. Choose persistent storage in your game.

1. Allocate `mp_replay_size(max_ticks)` bytes. Start an `mp_recorder_t` with
   `mp_record_begin(&rec, buffer, capacity, game_id, seed)`.
2. Call `mp_record_append(&rec, frame)` once per completed tick, starting
   at one. In rollback use the confirmation callback. On `ENOSPC` finish the
   valid prefix. `mp_record_finish(&rec)` seals the recording and returns its
   byte length or zero on error.
3. Save those bytes directly, or link `-lMP -lLZ4` and compress them with
   `mp_replay_pack` into a separate buffer. Allow `8 + LZ4_compressBound(size)`
   bytes for packed output. Packing allocates a temporary LZ4 work table.
   Unpack with `mp_replay_unpack` into a separate, bounded buffer.
4. Check `mp_replay_open(&replay, buffer, size, game_id)` before using the
   recording. Keep the buffer alive. Reset the simulation to its initial
   world and `replay.seed`. Use `mp_replay_frame(&replay, tick, &frame)` for
   ticks 1 through `replay.count`. Each frame restores pad state and edges
   at any index. Seeking the world still requires simulating earlier inputs
   or restoring a game-owned snapshot.

`MPRW` stores big-endian game ID, seed and tick count, four 11-byte pad
records per tick and a trailing CRC-32. Uncompressed size is `20 + 44 * ticks`.
`MPLZ` wraps the recording in a raw LZ4 block with a big-endian expanded size.
A replay contains inputs. It cannot reproduce an external world correction
by itself. Record that checkpoint separately or start a fresh recording from
the restored state.

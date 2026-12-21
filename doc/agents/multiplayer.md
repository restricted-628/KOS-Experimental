# Multiplayer

Integration owns the game-facing API in [libMP](../../addons/libMP/README.md)
and [multiplayer.h](../../addons/include/kos/multiplayer.h).
Keep seat ownership and edge detection in `players.c`, device snapshots in
`maple.c` and the optional UDP protocol in `lan.c`. Predictive state and frame replay live in `rollback.c`.
Checkpoints live in `checkpoint.c`. LAN and recorded inputs share `wire.c`.
The optional `replay_lz4.c` member is the only link to libLZ4. Coordinate changes to
device lifetimes with [Maple](maple-devices.md) and socket behavior with
[Networking](networking.md).

Run `gmake -C tests/multiplayer-test test` with the host compiler. Build libLZ4 and libMP,
then run `gmake -C tests/multiplayer-test dreamcast` for SH-4 loopback.
Build [Beacon Run](../../examples/dreamcast/multiplayer/) with `all lan rollback replay`.
Verify physical unplug and return, discovery, input ordering and loss on
two consoles separately from loopback.

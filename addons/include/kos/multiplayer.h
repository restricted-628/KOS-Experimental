/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black */
/** \file kos/multiplayer.h
    \brief Four stable player slots, controller input and optional LAN play.

    Link -lMP. One ordinary owner thread per session. Call mp_poll()
    once per simulation tick and consume session.frame. The game owns network
    startup. Rollback callbacks run inline on the calling thread.
*/
#ifndef KOS_MULTIPLAYER_H
#define KOS_MULTIPLAYER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <sys/cdefs.h>
__BEGIN_DECLS

#define MP_PLAYERS 4
#define MP_NO_PORT (-1)

typedef enum {
    MP_EMPTY, MP_LOCAL, MP_REMOTE, MP_BOT, MP_REPLAY
} mp_source_t;

/** Digital bits use the CONT_* masks. Axes are signed and triggers unsigned. */
typedef struct {
    uint32_t buttons;
    int8_t joyx, joyy, joy2x, joy2y;
    uint8_t ltrig, rtrig;
} mp_pad_t;

typedef struct {
    mp_pad_t pad;
    uint32_t pressed, released;
    mp_source_t source;
    int port;                  /**< 0..3 for a local pad, MP_NO_PORT otherwise. */
    bool connected;            /**< A disconnected player retains its slot. */
} mp_player_t;

/** Self-contained tick snapshot. Copy by value for in-memory replay. */
typedef struct {
    uint32_t tick;
    mp_player_t players[MP_PLAYERS];
} mp_frame_t;

typedef struct {
    mp_frame_t frame;
    unsigned limit;
    uint32_t join_button;
    uint32_t previous[MP_PLAYERS];
} mp_session_t;

/** Initialize 1..4 slots with Start to join. Set join_button to zero for
    manual assignment. Functions returning int report -1 with errno on error. */
int mp_init(mp_session_t *session, unsigned limit);

/** Start a tick and sample ports A through D. Unplugging releases held
    buttons once. A controller returning to the same port resumes its slot. */
void mp_poll(mp_session_t *session);

/** Alternative to mp_poll for custom input providers. Begin once, then
    supply each port once with mp_port_input. NULL marks a missing pad. */
void mp_begin(mp_session_t *session);
int mp_port_input(mp_session_t *session, unsigned port, const mp_pad_t *pad);

/** Claim the lowest free slot and return its zero-based index. Specify a
    unique port for MP_LOCAL or MP_NO_PORT for other sources. */
int mp_join(mp_session_t *session, mp_source_t source, int port);
int mp_leave(mp_session_t *session, unsigned player);
int mp_rebind(mp_session_t *session, unsigned player, unsigned port);

/** Set a bot, replay or external remote pad after mp_poll or mp_begin.
    NULL disconnects it. An omitted update retains held state. */
int mp_submit(mp_session_t *session, unsigned player, const mp_pad_t *pad);

/** Pixel rectangle for a view ordinal, independent of player slot.
    Two views stack vertically. Three use a full-width bottom view. */
typedef struct {
    unsigned x, y, width, height;
} mp_view_t;

int mp_viewport(unsigned view, unsigned count, unsigned width, unsigned height,
                mp_view_t *out);

/** Optional two-console IPv4 lockstep. Each side contributes slots 0 and 1
    of a two-slot session. Host owns global slots 0/1, guest owns 2/3.
    Use a shared nonzero game/version ID and a fresh nonzero local nonce.
    A NULL host address discovers the first matching host by LAN broadcast.
    Use only on trusted networks. These identifiers do not authenticate peers. */
typedef struct mp_lan mp_lan_t;
mp_lan_t *mp_lan_host(uint16_t port, uint32_t game, uint32_t nonce);
mp_lan_t *mp_lan_join(const char *host, uint16_t port, uint32_t game, uint32_t nonce);

/** Pump from an ordinary thread with monotonic milliseconds. Freezes local
    input on the first call for each tick. Returns 1 with a complete frame,
    0 while waiting, -1 on error. Keep pumping both peers. After timeout
    or transport failure close and start a new match with fresh nonces.
    Output must be separate from the local session. */
int mp_lan_step(mp_lan_t *lan, const mp_session_t *local, uint64_t now_ms,
                mp_frame_t *out);
void mp_lan_close(mp_lan_t *lan);

/** Optional predictive LAN play. Both ends must use the same window.
    simulate updates only the supplied copyable game state. It may run
    repeatedly for a tick. confirmed is optional and runs exactly once
    per locally confirmed tick, in order, for irreversible effects. */
#define MP_ROLLBACK_MAX 8
typedef struct mp_rollback mp_rollback_t;
typedef void (*mp_simulate_fn)(void *state, const mp_frame_t *frame);
typedef void (*mp_confirm_fn)(void *context, const mp_frame_t *frame);

typedef struct {
    void *state;                /**< Borrowed through mp_rollback_close. */
    size_t state_bytes;
    unsigned window;            /**< 1..MP_ROLLBACK_MAX speculative ticks. */
    mp_simulate_fn simulate;
    mp_confirm_fn confirmed;
    void *context;              /**< Passed only to confirmed. */
} mp_rollback_config_t;

typedef struct {
    uint32_t tick, confirmed;    /**< Latest simulated and confirmed ticks. */
    uint32_t corrections;        /**< Number of restores, excluding good guesses. */
} mp_rollback_stats_t;

/** Wrap a fresh, unused LAN endpoint. On success ownership transfers to
    the returned match. On failure the caller retains the endpoint. */
mp_rollback_t *mp_rollback_open(mp_lan_t *lan, const mp_rollback_config_t *config);

/** Supply one local tick, or NULL to service the network without advancing.
    Returns 1 if consumed, 0 if no new tick, -1 on error. Retry unconsumed
    input. On both 0 and 1, out reflects all corrections and the latest
    simulated tick. Render outside the callbacks. Do not reenter the match. */
int mp_rollback_step(mp_rollback_t *match, const mp_session_t *local,
                     uint64_t now_ms, mp_frame_t *out);
mp_rollback_stats_t mp_rollback_stats(const mp_rollback_t *match);
void mp_rollback_close(mp_rollback_t *match);

/** A checkpoint compares serialized game state at a shared tick. Supply
    separate, writable scratch containing the local state, never live game
    memory. Keep it unchanged between calls. Both peers use the same tick
    and byte length. Pump until nonzero without advancing the simulation.
    On repair validate and load the guest buffer before the next tick.
    A negative result ends this attempt. Discard failed transfers. */
enum { MP_CHECK_PENDING = 0, MP_CHECK_MATCH = 1, MP_CHECK_REPAIRED = 2 };
int mp_lan_checkpoint(mp_lan_t *lan, void *data, size_t bytes, uint64_t now_ms);
/** First drain predictions to the checkpoint with NULL local input. */
int mp_rollback_checkpoint(mp_rollback_t *match, void *data, size_t bytes,
                           uint64_t now_ms);

/** Portable input recording. Begin with tick one and append contiguous
    confirmed frames. The caller owns all storage. Finish returns the number
    of bytes to save, or zero on error. The published bytes are immutable. */
typedef struct {
    uint8_t *buffer;
    size_t capacity;
    uint32_t count;
} mp_recorder_t;

typedef struct {
    const uint8_t *records;
    uint32_t count, seed;
} mp_replay_t;

size_t mp_replay_size(uint32_t ticks);
int mp_record_begin(mp_recorder_t *rec, void *buffer, size_t capacity,
                    uint32_t game, uint32_t seed);
int mp_record_append(mp_recorder_t *rec, const mp_frame_t *frame);
size_t mp_record_finish(mp_recorder_t *rec);
int mp_replay_open(mp_replay_t *replay, const void *data, size_t size, uint32_t game);
/** Random access reconstructs both edges from the prior tick. */
int mp_replay_frame(const mp_replay_t *replay, uint32_t tick, mp_frame_t *out);

/** Optional libLZ4 storage. Pack a finished recording into a separate
    buffer. Unpack into caller storage before mp_replay_open. Both return
    bytes written or zero on error. Link -lMP -lLZ4 for these functions. */
size_t mp_replay_pack(const void *src, size_t bytes, void *dst, size_t capacity);
size_t mp_replay_unpack(const void *src, size_t bytes, void *dst, size_t capacity);

__END_DECLS
#endif

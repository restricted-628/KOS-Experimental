/* Private interface between the LAN transport and optional rollback. */
#ifndef MP_LAN_INTERNAL_H
#define MP_LAN_INTERNAL_H
#include "wire.h"
#include <sys/socket.h>
#include <netinet/in.h>

enum { HISTORY = 2 * MP_ROLLBACK_MAX };

typedef struct {
    unsigned window;
    uint32_t tick, known;
    /* Newest first. Each side may be one window ahead of the last
       common input, so two windows cover the worst possible gap. */
    uint8_t local[HISTORY][PAIR], remote[HISTORY][PAIR];
} mp_history_t;

typedef struct {
    uint8_t *data;
    uint32_t tick, bytes, crc, offset;
    uint32_t ack_tick, ack_crc, ack_bytes;
    uint64_t retry, progress;
    bool repair, done;
} mp_sync_t;

struct mp_lan {
    int fd, error;
    bool host, frozen, sent, received, buffered;
    struct sockaddr_in peer;
    uint32_t game, nonce, remote;
    uint64_t since, retry;
    mp_player_t own[2];
    uint8_t previous[PAIR], incoming[PAIR], next[PAIR];
    mp_frame_t frame;
    mp_history_t *history;
    mp_sync_t sync;
    int (*control)(mp_lan_t *, const uint8_t *, size_t);
};

int mp_send_packet(mp_lan_t *lan, const struct sockaddr_in *to, uint32_t dest,
                   uint8_t *buf, size_t size);
int mp_lan_receive(mp_lan_t *lan);
int mp_lan_send(mp_lan_t *lan, uint64_t now);
#endif

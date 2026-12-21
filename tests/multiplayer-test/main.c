/* Stable seats, view coverage and a real UDP match over loopback. */
#ifdef __sh__
#include <kos.h>
KOS_INIT_FLAGS(INIT_DEFAULT);
#endif
#include <kos/multiplayer.h>
#include <sys/socket.h>
#include <errno.h>
#include <stdio.h>
#include <unistd.h>
#include <string.h>

#define CHECK(x) do { if(!(x)) { printf("FAIL %d %s errno=%d\n", __LINE__, #x, errno); return -1; } } while(0)

#ifdef INJECT_LOSS
static bool drop, duplicate;
static unsigned lost;
ssize_t test_sendto(int fd, const void *buf, size_t len, int flags,
                    const struct sockaddr *addr, socklen_t size) {
    unsigned kind = ((const uint8_t *)buf)[3];
    if(kind >= 4 && kind <= 7 && !(lost & (1u << (kind - 4)))) {
        lost |= 1u << (kind - 4);
        return (ssize_t)len;
    }
    if(drop) {
        drop = false;
        return (ssize_t)len;
    }
    if(duplicate) {
        duplicate = false;
        sendto(fd, buf, len, flags, addr, size);
    }
    return sendto(fd, buf, len, flags, addr, size);
}
#endif

static int seats(void) {
    mp_session_t s;
    CHECK(mp_init(&s, 5) < 0 && errno == EINVAL);
    CHECK(!mp_init(&s, 4));
    mp_pad_t pad = { .buttons = 8, .joyy = -128 };
    mp_begin(&s);
    CHECK(!mp_port_input(&s, 3, &pad));
    CHECK(!mp_port_input(&s, 1, &pad));
    mp_player_t *p = s.frame.players;
    CHECK(p[0].pressed == 8 && p[0].port == 3 && p[1].port == 1);
    CHECK(mp_join(&s, MP_LOCAL, 3) < 0 && errno == EBUSY);
    CHECK(mp_rebind(&s, 1, 3) < 0 && errno == EBUSY);
    CHECK(mp_submit(&s, 1, &pad) < 0);
    mp_frame_t saved = s.frame;
    mp_begin(&s);
    CHECK(!mp_port_input(&s, 3, NULL) && !mp_port_input(&s, 1, &pad));
    CHECK(p[0].released == 8 && !p[0].connected && !p[1].pressed);
    CHECK(saved.players[0].pad.joyy == -128 && !p[0].pad.joyy);
    CHECK(mp_join(&s, MP_BOT, -1) == 2 && mp_join(&s, MP_REPLAY, -1) == 3);
    CHECK(mp_join(&s, MP_REMOTE, -1) < 0 && errno == ENOSPC);
    CHECK(!mp_submit(&s, 2, &pad) && !mp_submit(&s, 3, &saved.players[0].pad));
    CHECK(p[2].pressed == 8 && p[3].pad.joyy == -128);
    mp_begin(&s);
    CHECK(!mp_port_input(&s, 3, NULL) && !p[0].released && !p[2].pressed);
    mp_begin(&s);
    CHECK(!mp_port_input(&s, 3, &pad) && p[0].connected && p[0].pressed == 8);
    CHECK(!mp_rebind(&s, 0, 2) && !p[0].connected && p[0].port == 2);
    CHECK(!mp_leave(&s, 1) && !mp_port_input(&s, 1, &pad));
    CHECK(p[1].source == MP_EMPTY); /* Holding Start cannot rejoin. */
    CHECK(mp_join(&s, MP_REMOTE, -1) == 1 && !mp_submit(&s, 1, &pad));
    CHECK(!mp_submit(&s, 1, NULL) && p[1].released == 8);
    return 0;
}

static int views(void) {
    mp_view_t r;
    CHECK(mp_viewport(0, 0, 640, 480, &r) < 0);
    CHECK(mp_viewport(0, 4, 1, 2, &r) < 0);
    for(unsigned n = 1; n <= 4; ++n) {
        unsigned hits[7][9] = {0};
        for(unsigned v = 0; v < n; ++v) {
            CHECK(!mp_viewport(v, n, 9, 7, &r));
            CHECK(r.x + r.width <= 9 && r.y + r.height <= 7);
            for(unsigned y = r.y; y < r.y + r.height; ++y)
                for(unsigned x = r.x; x < r.x + r.width; ++x)
                    ++hits[y][x];
        }
        for(unsigned i = 0; i < 63; ++i)
            CHECK(hits[i / 9][i % 9] == 1);
    }
    return 0;
}

static int match(uint16_t port) {
    mp_session_t a, b;
    CHECK(!mp_init(&a, 2) && !mp_init(&b, 2));
    CHECK(mp_join(&a, MP_LOCAL, 3) == 0 && mp_join(&a, MP_BOT, -1) == 1);
    CHECK(mp_join(&b, MP_LOCAL, 0) == 0);
    CHECK(!mp_lan_join("bad", port, 1, 1) && errno == EINVAL);
    mp_lan_t *host = mp_lan_host(port, 77, 1);
    mp_lan_t *guest = mp_lan_join("127.0.0.1", port, 77, 2);
    mp_lan_t *other = mp_lan_join("127.0.0.1", port, 99, 3);
    CHECK(host && guest && other);
    mp_frame_t left = { .tick = 123 }, right = {0};
    CHECK(mp_lan_step(other, &b, 0, &left) == 0 && left.tick == 123);
    CHECK(mp_lan_step(other, &b, 30000, &left) < 0 && errno == ETIMEDOUT);
    mp_lan_close(other);
    CHECK(mp_lan_step(host, &a, 0, &a.frame) < 0 && errno == EINVAL);
    uint64_t now = 0;
    for(unsigned tick = 1; tick <= 64; ++tick) {
        mp_begin(&a);
        mp_begin(&b);
        mp_pad_t pad = { 0x81000000u | tick, -128, 127, -32, 42, 201, 255 };
        CHECK(!mp_port_input(&a, 3, &pad) && !mp_submit(&a, 1, &pad));
        pad.buttons = 8;
        CHECK(!mp_port_input(&b, 0, tick == 5 ? NULL : &pad));
        if(tick == 12)
            CHECK(!mp_port_input(&b, 2, &pad));
#ifdef INJECT_LOSS
        drop = tick == 1;
        duplicate = tick == 23;
#endif
        /* Discovery can take longer than the established match timeout. */
        if(tick == 1) {
            CHECK(!mp_lan_step(guest, &b, now, &right));
            now += 6000;
        }
        int h = 0, g = 0;
        for(int i = 0; i < 500 && !(h && g); ++i, ++now) {
            if(!h)
                h = mp_lan_step(host, &a, now, &left);
#ifdef INJECT_LOSS
            drop = tick == 7 && i == 0;
#endif
            if(!g)
                g = mp_lan_step(guest, &b, now, &right);
            CHECK(h >= 0 && g >= 0);
            if(i == 0)
                CHECK(!mp_port_input(&a, 3, NULL)); /* Frozen until delivery. */
#ifdef __sh__
            thd_sleep(1);
#endif
            /* If one side lost a packet, let the other send the next tick. */
            if(tick == 7 && g && !h) {
                mp_frame_t ignored;
                CHECK(mp_lan_step(guest, &b, now, &ignored) == 0);
            }
        }
        if(!h || !g)
            printf("tick=%u host=%d guest=%d\n", tick, h, g);
        CHECK(h && g && left.tick == tick && right.tick == tick);
        for(int i = 0; i < 4; ++i) {
            const mp_player_t *x = &left.players[i], *y = &right.players[i];
            CHECK(x->connected == y->connected && x->pad.buttons == y->pad.buttons);
            CHECK(x->pressed == y->pressed && x->released == y->released);
        }
        CHECK(left.players[0].source == MP_LOCAL && right.players[0].source == MP_REMOTE);
        CHECK(right.players[0].pad.buttons == (0x81000000u | tick));
        CHECK(right.players[1].pad.joyx == -128 && right.players[1].pad.joyy == 127);
        CHECK(right.players[1].pad.joy2x == -32 && right.players[1].pad.joy2y == 42);
        CHECK(right.players[1].pad.ltrig == 201 && right.players[1].pad.rtrig == 255);
        CHECK(left.players[2].released == (tick == 5 ? 8u : 0u));
        CHECK(left.players[2].pressed == (tick == 1 || tick == 6 ? 8u : 0u));
        CHECK(left.players[3].connected == (tick >= 12));
    }
    mp_lan_close(guest);
    CHECK(!mp_lan_step(host, &a, now, &left));
    CHECK(mp_lan_step(host, &a, now + 5000, &left) < 0 && errno == ETIMEDOUT);
    CHECK(left.tick == 64);
    mp_lan_close(host);
    return 0;
}

/* Compare both peers with an independently stepped, delay-free match.
   Include history-dependent button edges and joins/leaves in the digest. */
typedef struct { uint32_t tick, digest; } world_t;
typedef struct { world_t events; bool bad; } log_t;

static void simulate(void *data, const mp_frame_t *frame) {
    world_t *w = data;
    ++w->tick;
    for(unsigned i = 0; i < MP_PLAYERS; ++i) {
        const mp_player_t *p = &frame->players[i];
        w->digest = 131u * w->digest + frame->tick + p->pad.buttons +
                    3 * p->pressed + 7 * p->released + 17 * p->pad.joyx +
                    p->pad.rtrig + 19 * p->connected + (p->source != MP_EMPTY);
    }
}

static void confirm(void *data, const mp_frame_t *frame) {
    log_t *log = data;
    if(frame->tick != log->events.tick + 1)
        log->bad = true;
    simulate(&log->events, frame);
}

static mp_pad_t controls(unsigned tick, unsigned i) {
    return (mp_pad_t){ .buttons = (tick * (i + 1)) & 15,
                       .joyx = (int)(tick % 128) - 64, .rtrig = tick + i };
}

static bool present(unsigned tick, unsigned i) {
    return i != 2 || (tick % 13) > 2;
}

/* A one-tick window and lockstep both send 64 bytes. Only the protocol
   version distinguishes them. A mismatch must never start the game. */
static int incompatible(uint16_t port) {
    mp_session_t local;
    mp_frame_t out = {0};
    world_t world = {0};
    mp_rollback_config_t config = { &world, sizeof(world), 1, simulate, NULL, NULL };
    mp_lan_t *host = mp_lan_host(port, 8, 1);
    mp_lan_t *guest = mp_lan_join("127.0.0.1", port, 8, 2);
    CHECK(host && guest && !mp_init(&local, 2));
    mp_rollback_t *m = mp_rollback_open(guest, &config);
    CHECK(m);
    for(unsigned i = 0; i < 16; ++i) {
        CHECK(!mp_rollback_step(m, &local, i * 50, &out));
        CHECK(!mp_lan_step(host, &local, i * 50, &out));
#ifdef __sh__
        thd_sleep(1);
#endif
    }
    CHECK(!mp_rollback_open(host, &config) && errno == EBUSY);
    CHECK(mp_rollback_step(m, &local, 30000, &out) < 0 && errno == ETIMEDOUT);
    CHECK(world.tick == 0);
    mp_rollback_close(m);
    mp_lan_close(host);
    return 0;
}

static int rollback(uint16_t port, unsigned window) {
    enum { TICKS = 96 };
    mp_session_t local[2];
    mp_rollback_t *match[2];
    world_t game[2] = {0}, reference = {0};
    log_t log[2] = {0};
    mp_frame_t exact = {0}, output[2] = {0};
    for(unsigned t = 1; t <= TICKS; ++t) {
        exact.tick = t;
        for(unsigned i = 0; i < MP_PLAYERS; ++i) {
            mp_player_t *p = &exact.players[i];
            uint32_t old = p->pad.buttons;
            p->source = MP_BOT;
            p->connected = present(t, i);
            p->pad = p->connected ? controls(t, i) : (mp_pad_t){0};
            p->pressed = p->pad.buttons & ~old;
            p->released = old & ~p->pad.buttons;
        }
        simulate(&reference, &exact);
    }
    for(int i = 0; i < 2; ++i) {
        CHECK(!mp_init(&local[i], 2));
        CHECK(mp_join(&local[i], MP_BOT, -1) == 0);
        CHECK(mp_join(&local[i], MP_BOT, -1) == 1);
        mp_lan_t *lan = i ? mp_lan_join("127.0.0.1", port, 7, 41)
                          : mp_lan_host(port, 7, 31);
        CHECK(lan);
        mp_rollback_config_t config = { &game[i], sizeof(world_t), 0,
                                        simulate, confirm, &log[i] };
        CHECK(!mp_rollback_open(lan, &config) && errno == EINVAL);
        config.window = window;
        config.state_bytes = SIZE_MAX;
        CHECK(!mp_rollback_open(lan, &config) && errno == EOVERFLOW);
        config.state_bytes = sizeof(world_t);
        match[i] = mp_rollback_open(lan, &config);
        CHECK(match[i]);
    }

    unsigned blocked = 0, peak = 0;
    uint64_t now = 0;
    for(unsigned n = 0; n < 1500; ++n, now += 8) {
        /* Hold the host still until the guest hits the prediction cap. */
        for(unsigned i = 0; i < 2; ++i) {
            if(i == 0 && game[0].tick >= 1 && !blocked)
                continue;
            unsigned t = game[i].tick + 1;
            mp_begin(&local[i]);
            for(unsigned j = 0; j < 2; ++j) {
                unsigned slot = 2 * i + j;
                mp_pad_t pad = controls(t, slot);
                CHECK(!mp_submit(&local[i], j, present(t, slot) ? &pad : NULL));
            }
#ifdef INJECT_LOSS
            /* Limit faults to this pump. An idle pump must not drop the
               next discovery retry several hundred milliseconds later. */
            drop = game[i].tick && n % 17 == 6;
            duplicate = game[i].tick && n % 23 == 9;
#endif
            int advanced = mp_rollback_step(match[i], t <= TICKS ? &local[i] : NULL,
                                            now, &output[i]);
#ifdef INJECT_LOSS
            drop = duplicate = false;
#endif
            CHECK(advanced >= 0);
            mp_rollback_stats_t s = mp_rollback_stats(match[i]);
            CHECK(s.tick == t - 1 + (unsigned)advanced && s.tick == game[i].tick);
            CHECK(output[i].tick == s.tick && s.confirmed == log[i].events.tick);
            CHECK(s.tick - s.confirmed <= window && !log[i].bad);
            if(s.tick - s.confirmed > peak)
                peak = s.tick - s.confirmed;
            if(i == 1 && !advanced && s.tick - s.confirmed == window && game[0].tick)
                ++blocked;
        }
        if(log[0].events.tick == TICKS && log[1].events.tick == TICKS)
            break;
#ifdef __sh__
        thd_sleep(1);
#endif
    }
    if(peak != window || !blocked || log[0].events.tick != TICKS || log[1].events.tick != TICKS)
        printf("window %u peak %u blocked %u games %u/%u confirmed %u/%u\n",
               window, peak, blocked, (unsigned)game[0].tick, (unsigned)game[1].tick,
               (unsigned)log[0].events.tick, (unsigned)log[1].events.tick);
    CHECK(peak == window && blocked);
    for(int i = 0; i < 2; ++i) {
        CHECK(game[i].tick == TICKS && game[i].digest == reference.digest);
        CHECK(log[i].events.tick == TICKS && log[i].events.digest == reference.digest);
    }
    CHECK(mp_rollback_stats(match[1]).corrections > 0);
    CHECK(mp_rollback_step(match[0], NULL, now + 5001, &output[0]) < 0 &&
          errno == ETIMEDOUT);
    mp_rollback_close(match[0]);
    mp_rollback_close(match[1]);
    return 0;
}

static int recordings(void) {
    static uint8_t raw[2048], packed[2400], again[2048];
    mp_recorder_t writer;
    mp_replay_t replay;
    mp_session_t s;
    mp_frame_t frame;
    CHECK(!mp_init(&s, 4));
    CHECK(!mp_record_begin(&writer, raw + 1, mp_replay_size(32), 55, 123));
    for(int i = 0; i < 4; ++i)
        CHECK(mp_join(&s, MP_BOT, -1) == i);
    for(unsigned t = 1; t <= 32; ++t) {
        mp_begin(&s);
        for(unsigned i = 0; i < 4; ++i) {
            mp_pad_t pad = controls(t, i);
            CHECK(!mp_submit(&s, i, present(t, i) ? &pad : NULL));
        }
        CHECK(!mp_record_append(&writer, &s.frame));
        CHECK(mp_record_append(&writer, &s.frame) < 0 && errno == EINVAL);
    }
    mp_begin(&s);
    CHECK(mp_record_append(&writer, &s.frame) < 0 && errno == ENOSPC);
    size_t size = mp_record_finish(&writer);
    CHECK(size == mp_replay_size(32) && !mp_record_finish(&writer));
    CHECK(mp_replay_open(&replay, raw + 1, size, 56) < 0);
    for(size_t n = 0; n < size; ++n)
        CHECK(mp_replay_open(&replay, raw + 1, n, 55) < 0);
    raw[23] ^= 1;
    CHECK(mp_replay_open(&replay, raw + 1, size, 55) < 0);
    raw[23] ^= 1;
    CHECK(!mp_replay_pack(raw + 1, size, raw, sizeof(raw)));
    CHECK(!mp_replay_pack(raw + 1, size, packed, 10));
    size_t bytes = mp_replay_pack(raw + 1, size, packed, sizeof(packed));
    CHECK(bytes > 8 && !mp_replay_unpack(packed, bytes, again, size - 1));
    CHECK(!mp_replay_unpack(packed, bytes - 1, again, size));
    CHECK(mp_replay_unpack(packed, bytes, again, size) == size);
    CHECK(!memcmp(again, raw + 1, size));
    CHECK(!mp_replay_open(&replay, again, size, 55));
    CHECK(replay.seed == 123 && replay.count == 32);
    CHECK(mp_replay_frame(&replay, 0, &frame) < 0);
    CHECK(mp_replay_frame(&replay, 33, &frame) < 0);
    for(unsigned t = 32; t; --t) {
        CHECK(!mp_replay_frame(&replay, t, &frame) && frame.tick == t);
        for(unsigned i = 0; i < 4; ++i) {
            mp_player_t p = frame.players[i];
            mp_pad_t pad = present(t, i) ? controls(t, i) : (mp_pad_t){0};
            uint32_t old = t > 1 && present(t - 1, i) ? controls(t - 1, i).buttons : 0;
            CHECK(p.source == MP_REPLAY && p.port == -1 && p.connected == present(t, i));
            CHECK(p.pad.joyx == pad.joyx && p.pad.rtrig == pad.rtrig);
            CHECK(p.pad.buttons == pad.buttons && p.released == (old & ~pad.buttons));
            CHECK(p.pressed == (pad.buttons & ~old));
        }
    }
    return 0;
}

/* Both sides reach the same checkpoint independently. Lose the first
   response in each phase on the host test and continue past the repair. */
static int checkpoints(uint16_t port, bool predict) {
    static uint8_t data[2][997];
    mp_session_t local;
    mp_frame_t f[2] = {0};
    world_t world[2] = {0};
    mp_lan_t *link[2] = { mp_lan_host(port, 99, 7),
                          mp_lan_join("127.0.0.1", port, 99, 8) };
    mp_rollback_t *rb[2] = {0};
    CHECK(link[0] && link[1] && !mp_init(&local, 2));
    for(unsigned j = 0; j < sizeof(data[0]); ++j)
        data[0][j] = data[1][j] = j;
    if(predict) {
        for(int i = 0; i < 2; ++i) {
            mp_rollback_config_t cfg = { &world[i], sizeof(world[i]), 4, simulate, NULL, NULL };
            rb[i] = mp_rollback_open(link[i], &cfg);
            CHECK(rb[i]);
        }
    }
    unsigned target[2] = { 2, 2 };
    bool started[2] = {0};
#ifdef INJECT_LOSS
    lost = 0;
#endif
    for(uint64_t now = 0; now < 12000; now += 5) {
        for(int i = 0; i < 2; ++i) {
            if(f[i].tick < target[i]) {
                int rc = predict ? mp_rollback_step(rb[i], &local, now, &f[i])
                                 : mp_lan_step(link[i], &local, now, &f[i]);
                CHECK(rc >= 0);
                continue;
            }
            if(predict && mp_rollback_stats(rb[i]).confirmed != target[i]) {
                CHECK(mp_rollback_checkpoint(rb[i], data[i], sizeof(data[i]), now) < 0 &&
                      errno == EAGAIN);
                CHECK(!mp_rollback_step(rb[i], NULL, now, &f[i]));
                continue;
            }
            if(!started[i] && i && target[i] == 6)
                data[i][996] ^= 42;
            started[i] = true;
            int rc = predict ? mp_rollback_checkpoint(rb[i], data[i], sizeof(data[i]), now)
                             : mp_lan_checkpoint(link[i], data[i], sizeof(data[i]), now);
            CHECK(rc >= 0);
            if(rc) {
                CHECK(rc == (target[i] == 6 ? MP_CHECK_REPAIRED : MP_CHECK_MATCH));
                CHECK(!memcmp(data[0], data[1], sizeof(data[0])));
                started[i] = false;
                target[i] += 4;
            }
        }
        if(target[0] == 14 && target[1] == 14)
            break;
#ifdef __sh__
        thd_sleep(1);
#endif
    }
    CHECK(target[0] == 14 && target[1] == 14);
#ifdef INJECT_LOSS
    CHECK(lost == 15);
#endif
    for(int i = 0; i < 2; ++i) {
        if(predict) mp_rollback_close(rb[i]);
        else mp_lan_close(link[i]);
    }
    return 0;
}

int main(void) {
#ifdef __sh__
    CHECK(!net_init_loopback());
    uint16_t port = 30246;
#else
    uint16_t port = 20000 + getpid() % 20000;
#endif
    int failed = seats() || views() || match(port) ||
                 rollback(port + 1, 1) || rollback(port + 2, 4) ||
                 rollback(port + 3, MP_ROLLBACK_MAX) || incompatible(port + 4) ||
                 recordings() || checkpoints(port + 5, false) || checkpoints(port + 6, true);
    puts(failed ? "RESULT: FAIL (multiplayer)" : "RESULT: PASS (multiplayer loopback)");
#ifdef __sh__
    net_shutdown();
#endif
    return failed;
}

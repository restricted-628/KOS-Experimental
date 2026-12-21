/* Beacon Run, a shared-screen race for one to four players.
   Build the same simulation with local Maple input or two consoles. */
#include <kos.h>
#include <kos/multiplayer.h>
#include <stdlib.h>
#include <string.h>

#define GAME_ID 0x42434e02u

#if defined(BEACON_HOST) || defined(BEACON_GUEST)
#define LAN
KOS_INIT_FLAGS(INIT_DEFAULT | INIT_NET);
#else
KOS_INIT_FLAGS(INIT_DEFAULT);
#endif

typedef struct { int x, y, score, dash; } runner_t;
typedef struct {
    runner_t runners[MP_PLAYERS];
    int bx, by;
} world_t;

static world_t game = {
    .runners = { {80, 120, 0, 0}, {560, 354, 0, 0},
                 {560, 120, 0, 0}, {80, 354, 0, 0} },
    .bx = 320, .by = 240
};
static bool finished;
static const uint16_t team[] = { 0x4fba, 0xfbea, 0xc4ff, 0x9630 };
enum { WHITE = 0xffff, GOLD = 0xff29, DIM = 0x84b5, LINE = 0x2228 };

static void rect(int x, int y, int w, int h, uint16_t color) {
    for(int j = 0; j < h; ++j)
        for(int i = 0; i < w; ++i)
            vram_s[(y + j) * 640 + x + i] = color;
}

static void label(int x, int y, uint16_t color, const char *text) {
    bfont_draw_str_ex(vram_s + 640 * y + x, 640, color, 0, 16, false, text);
}

static void draw(const mp_frame_t *f, const char *mode) {
    vid_clear(9, 17, 34);
    label(32, 16, WHITE, "BEACON RUN");
    label(392, 16, GOLD, mode);
    for(int y = 120; y <= 360; y += 40)
        for(int x = 80; x <= 560; x += 40)
            rect(x, y, 2, 2, LINE);
    rect(32, 84, 576, 2, LINE);
    rect(32, 390, 576, 2, LINE);
    int radius = 10 + (f->tick / 8) % 4;
    for(int y = -radius; y <= radius; ++y) {
        int w = radius - abs(y);
        rect(game.bx - w, game.by + y, w * 2 + 1, 1, GOLD);
    }
    rect(game.bx - 3, game.by - 3, 7, 7, WHITE);
    for(int i = 0; i < MP_PLAYERS; ++i) {
        const mp_player_t *p = &f->players[i];
        runner_t r = game.runners[i];
        int x = 32 + 146 * i;
        char status[16];
        if(p->connected) {
            snprintf(status, sizeof(status), "P%d  %02d", i + 1, r.score);
            rect(r.x - 9, r.y - 7, 19, 15, team[i]);
            rect(r.x - 6, r.y - 10, 13, 21, team[i]);
            rect(r.x - 6, r.y - 4, 13, 6, LINE);
            rect(r.x - 3, r.y - 3, 2, 3, WHITE);
            rect(r.x + 2, r.y - 3, 2, 3, WHITE);
            rect(r.x - 9, r.y + 13, 18 - r.dash / 2, 2, team[i]);
        }
        else {
            snprintf(status, sizeof(status), "P%d  %s", i + 1,
                     p->source == MP_EMPTY ? "OPEN" : "AWAY");
        }
        rect(x, 52, 4, 20, team[i]);
        label(x + 12, 50, p->connected ? team[i] : DIM, status);
    }
    label(32, 402, WHITE, "START join   D-pad / stick move   A dash");
    label(32, 432, DIM, "X add bot    Y remove bot    B + START exit");
    vid_waitvbl();
    vid_flip(-1);
}

static int clamp(int n, int min, int max) {
    return n < min ? min : n > max ? max : n;
}

/* No port numbers, network calls, clocks or local-only decisions here. */
static void advance(void *state, const mp_frame_t *f) {
    world_t *world = state;
    for(int i = 0; i < MP_PLAYERS; ++i) {
        const mp_player_t *p = &f->players[i];
        if(!p->connected)
            continue;
        runner_t *r = &world->runners[i];
        uint32_t b = p->pad.buttons;
        int dx = ((b & CONT_DPAD_RIGHT) || p->pad.joyx > 32) -
                 ((b & CONT_DPAD_LEFT) || p->pad.joyx < -32);
        int dy = ((b & CONT_DPAD_DOWN) || p->pad.joyy > 32) -
                 ((b & CONT_DPAD_UP) || p->pad.joyy < -32);
        if(!r->dash && (p->pressed & CONT_A))
            r->dash = 36;
        int speed = r->dash > 31 ? 9 : 3;
        if(r->dash)
            --r->dash;
        r->x = clamp(r->x + dx * speed, 44, 595);
        r->y = clamp(r->y + dy * speed, 98, 372);
        if(abs(world->bx - r->x) < 18 && abs(world->by - r->y) < 18) {
            r->score = (r->score + 1) % 100;
            world->bx = 60 + (world->bx * 73 + f->tick) % 520;
            world->by = 110 + (world->by * 37 + f->tick) % 255;
        }
    }
}

/* A predicted button combination must never end the game. */
static void confirmed(void *context, const mp_frame_t *f) {
    bool *quit = context;
    for(int i = 0; i < MP_PLAYERS; ++i) {
        uint32_t b = f->players[i].pad.buttons;
        if((b & (CONT_START | CONT_B)) == (CONT_START | CONT_B))
            *quit = true;
    }
}

static void sample(mp_session_t *s, int base) {
    mp_poll(s);
    for(unsigned i = 0; i < s->limit; ++i) {
        const mp_player_t *p = &s->frame.players[i];
        if(p->source != MP_LOCAL)
            continue;
        if(p->pressed & CONT_X)
            mp_join(s, MP_BOT, MP_NO_PORT);
        if(p->pressed & CONT_Y) {
            for(unsigned j = 0; j < s->limit; ++j)
                if(s->frame.players[j].source == MP_BOT) {
                    mp_leave(s, j);
                    break;
                }
        }
    }
    for(unsigned i = 0; i < s->limit; ++i) {
        if(s->frame.players[i].source != MP_BOT)
            continue;
        runner_t r = game.runners[base + i];
        mp_pad_t pad = { .joyx = clamp((game.bx - r.x) * 8, -127, 127),
                         .joyy = clamp((game.by - r.y) * 8, -127, 127) };
        mp_submit(s, i, &pad);
    }
}

#ifdef LAN
/* This game's two SH-4 builds share a pointer-free, padding-free layout.
   Replace this with an explicit save format for a larger game. */
_Static_assert(sizeof(world_t) == 18 * sizeof(int), "Check Beacon world layout");

#ifdef BEACON_ROLLBACK
static int checkpoint(mp_rollback_t *match, mp_frame_t *frame) {
    while(mp_rollback_stats(match).confirmed < frame->tick) {
        if(mp_rollback_step(match, NULL, timer_ms_gettime64(), frame) < 0)
            return -1;
        thd_sleep(1);
    }
#else
static int checkpoint(mp_lan_t *link) {
#endif
    world_t copy = game;
    int rc;
    do {
#ifdef BEACON_ROLLBACK
        rc = mp_rollback_checkpoint(match, &copy, sizeof(copy), timer_ms_gettime64());
#else
        rc = mp_lan_checkpoint(link, &copy, sizeof(copy), timer_ms_gettime64());
#endif
        if(!rc)
            thd_sleep(1);
    } while(!rc);
    if(rc == MP_CHECK_REPAIRED) {
        if(copy.bx < 60 || copy.bx >= 580 || copy.by < 110 || copy.by >= 365)
            return -1;
        for(int i = 0; i < MP_PLAYERS; ++i) {
            runner_t r = copy.runners[i];
            if(r.x < 44 || r.x > 595 || r.y < 98 || r.y > 372 ||
               r.score < 0 || r.score > 99 || r.dash < 0 || r.dash > 36)
                return -1;
        }
        game = copy;
        puts("Beacon Run synchronized");
    }
    return rc;
}
#endif

#ifdef BEACON_REPLAY
static int record_round(mp_session_t *local) {
    enum { TICKS = 1200 };
    world_t initial = game;
    mp_recorder_t rec;
    mp_replay_t replay;
    mp_frame_t frame;
    size_t capacity = mp_replay_size(TICKS);
    uint8_t *raw = malloc(capacity), *packed = malloc(capacity * 2);
    int result = 1;
    if(!raw || !packed || mp_record_begin(&rec, raw, capacity, GAME_ID, 0) < 0)
        goto done;

    while(!finished && rec.count < TICKS) {
        sample(local, 0);
        if(!local->frame.players[0].connected && !rec.count) {
            draw(&local->frame, "START TO RECORD");
            continue;
        }
        frame = local->frame;
        frame.tick = rec.count + 1;
        if(mp_record_append(&rec, &frame) < 0)
            goto done;
        advance(&game, &frame);
        confirmed(&finished, &frame);
        draw(&frame, "RECORDING");
    }

    world_t expected = game;
    size_t size = mp_record_finish(&rec);
    size_t bytes = mp_replay_pack(raw, size, packed, capacity * 2);
    if(!bytes)
        goto done;
    /* Use RAM so the demonstration never overwrites a VMU save. */
    FILE *file = fopen("/ram/beacon.mpl", "wb");
    if(!file)
        goto done;
    size_t written = fwrite(packed, 1, bytes, file);
    if(fclose(file) || written != bytes)
        goto done;
    file = fopen("/ram/beacon.mpl", "rb");
    if(!file)
        goto done;
    size_t read = fread(packed, 1, bytes, file);
    if(fclose(file) || read != bytes ||
       mp_replay_unpack(packed, bytes, raw, capacity) != size ||
       mp_replay_open(&replay, raw, size, GAME_ID) < 0)
        goto done;

    game = initial;
    for(uint32_t t = 1; t <= replay.count; ++t) {
        if(mp_replay_frame(&replay, t, &frame) < 0)
            goto done;
        advance(&game, &frame);
        draw(&frame, "REPLAY");
    }
    result = memcmp(&expected, &game, sizeof(game)) != 0;
    puts(result ? "RESULT: FAIL (Beacon replay)" : "RESULT: PASS (Beacon replay)");
done:
    free(packed);
    free(raw);
    return result;
}
#endif

int main(void) {
    if(vid_set_mode_checked(DM_640x480 | DM_MULTIBUFFER, PM_RGB565) < 0)
        return 1;
    mp_session_t local;
#ifdef LAN
    mp_init(&local, 2);
    uint32_t nonce = (uint32_t)timer_us_gettime64() | 1u;
#ifdef BEACON_HOST
    int base = 0;
    mp_lan_t *link = mp_lan_host(30246, GAME_ID, nonce);
    const char *mode = "HOST    P1 + P2";
#else
    int base = 2;
    mp_lan_t *link = mp_lan_join(NULL, 30246, GAME_ID, nonce);
    const char *mode = "GUEST   P3 + P4";
#endif
    if(!link) {
        perror("Open LAN");
        return 1;
    }
    mp_frame_t frame = {0};
    draw(&frame, "FINDING PEER...");
#ifdef BEACON_ROLLBACK
    mp_rollback_config_t config = {
        .state = &game, .state_bytes = sizeof(game), .window = 4,
        .simulate = advance, .confirmed = confirmed, .context = &finished
    };
    mp_rollback_t *match = mp_rollback_open(link, &config);
    if(!match) {
        perror("Rollback setup");
        mp_lan_close(link);
        return 1;
    }
    while(!finished) {
        sample(&local, base);
        int ready;
        while(!(ready = mp_rollback_step(match, &local, timer_ms_gettime64(), &frame)))
            thd_sleep(1);
        if(ready < 0) {
            perror("Rollback match");
            mp_rollback_close(match);
            return 1;
        }
        if(frame.tick % 300 == 0 && checkpoint(match, &frame) < 0) {
            mp_rollback_close(match);
            return 1;
        }
        mp_rollback_stats_t stats = mp_rollback_stats(match);
        char hud[20];
        snprintf(hud, sizeof(hud), "%.5s  +%u  R%04u", mode,
                 (unsigned)(stats.tick - stats.confirmed),
                 (unsigned)(stats.corrections % 10000));
        draw(&frame, hud);
    }
    /* Keep sending the final input briefly in case a packet was lost. */
    uint64_t end = timer_ms_gettime64() + 250;
    while(timer_ms_gettime64() < end) {
        if(mp_rollback_step(match, NULL, timer_ms_gettime64(), &frame) < 0)
            break;
        thd_sleep(5);
    }
    mp_rollback_close(match);
#else
    while(!finished) {
        sample(&local, base);
        int ready;
        while(!(ready = mp_lan_step(link, &local, timer_ms_gettime64(), &frame)))
            thd_sleep(1);
        if(ready < 0) {
            perror("LAN match");
            mp_lan_close(link);
            return 1;
        }
        advance(&game, &frame);
        confirmed(&finished, &frame);
        if(frame.tick % 300 == 0 && checkpoint(link) < 0) {
            mp_lan_close(link);
            return 1;
        }
        draw(&frame, mode);
    }
    mp_lan_close(link);
#endif
#elif defined(BEACON_REPLAY)
    mp_init(&local, MP_PLAYERS);
    return record_round(&local);
#else
    mp_init(&local, MP_PLAYERS);
    while(!finished) {
        sample(&local, 0);
        advance(&game, &local.frame);
        confirmed(&finished, &local.frame);
        draw(&local.frame, "LOCAL   P1 - P4");
    }
#endif
    return 0;
}

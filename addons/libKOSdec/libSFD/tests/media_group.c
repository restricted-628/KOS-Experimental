/* Dreamcast integration probe. Put av_fixture.py's av.adx and av.sfd
   on the disc. Decode all pictures without a graphics backend. */
#include <kos.h>
#include <kosdec/ahx_player.h>
#include <kosdec/sfd_audio_group.h>
#include <kosdec/sfd_auto.h>
#include <kosdec/sfd_disc_file.h>
#include "../../libAHX/tests/silent.h"
#include <stdalign.h>
#include <stdlib.h>
#include <string.h>

KOS_INIT_FLAGS(INIT_DEFAULT);

#define CHECK(x) do { if(!(x)) { printf("MEDIA FAIL line %d errno=%d\n", __LINE__, errno); \
    for(;;) thd_sleep(500); } } while(0)

#ifndef MEDIA_STRESS
#define MEDIA_STRESS 0
#endif

#ifndef MEDIA_TRACK
#define MEDIA_TRACK 0
#endif

#ifndef MEDIA_DISC
#define MEDIA_DISC 0
#endif

enum { CHANNELS = MEDIA_STRESS ? 3 : 2, CAPACITY = 8192, SOUND = 8192, BLOCKS = 10 };
struct slot {
    struct kosdec_adx_player player;
    struct kosdec_adx_worker worker;
    struct kosdec_adx_player_info info;
    uint64_t id;
    alignas(32) uint8_t stack[32768];
    int16_t pcm[2 * CAPACITY], scratch[SOUND / 2 + 1];
    void *storage;
    struct kosdec_ahx_stream *voice;
};
static struct slot slots[CHANNELS];
static struct kosdec_adx_stream music;
static uint8_t speech[sizeof(silent) + 14 * (BLOCKS - 1)];

static struct kosdec_adx_input_result read_music(void *data, uint32_t offset,
    uint8_t *dst, size_t bytes) {
    memcpy(dst, (const uint8_t *)data + offset, bytes);
    return (struct kosdec_adx_input_result){KOSDEC_ADX_INPUT_DATA, bytes};
}

static enum kosdec_ahx_read_status read_voice(void *data, uint64_t off, void *dst,
    size_t bytes, size_t *size) {
    memcpy(dst, (const uint8_t *)data + off, bytes);
    *size = bytes;
    return KOSDEC_AHX_READ_BYTES;
}

struct movie_probe {
    struct kosdec_sfd_playback_parts *parts;
    bool checked_format;
    uint64_t frames;
    unsigned pictures;
    bool finished;
};

static int observe_movie(void *context) {
    struct movie_probe *probe = context;
    struct kosdec_sfd_playback_parts *parts = probe->parts;
    struct kosdec_sfd_audio_stream_status audio;
    CHECK(kosdec_sfd_audio_stream_get_status(parts->stream, &audio));
    if(audio.source_frames && !probe->checked_format) {
        struct kosdec_sfd_audio_info info;
        CHECK(kosdec_sfd_audio_get_info(parts->audio, &info) == KOSDEC_ADX_DONE);
        CHECK(info.adx.channels == (MEDIA_TRACK ? 2 : 1));
        CHECK(info.adx.sample_rate == (MEDIA_TRACK ? 32000u : 44100u));
        probe->checked_format = true;
    }
    if(audio.source_frames > probe->frames) probe->frames = audio.source_frames;
    struct kosdec_sfd_mpeg_frame picture;
    enum kosdec_sfd_present_result r = kosdec_sfd_present_pull(parts->title.present, &picture);
    if(r == KOSDEC_SFD_PRESENT_FRAME || r == KOSDEC_SFD_PRESENT_UNTIMED) {
        CHECK(picture.index == probe->pictures++);
        CHECK(kosdec_sfd_present_release(parts->title.present) == KOSDEC_SFD_PRESENT_OK);
    }
    probe->finished = kosdec_sfd_playback_finished(parts->playback);
    return 0;
}

static int start_music(void *context) {
    struct kosdec_adx_auto *service = context;
    struct kosdec_adx_auto_status status;
    CHECK(!irq_inside_int());
    CHECK(kosdec_adx_auto_call(service, NULL, NULL, &status) < 0 && errno == EDEADLK);
    return kosdec_adx_player_start(&slots[0].player);
}

struct game_probe { bool voice_started, finished; };

static int observe_game(void *context) {
    struct game_probe *game = context;
    unsigned ended = 0;
    for(unsigned i = 0; i < CHANNELS; ++i) {
        CHECK(!kosdec_adx_player_get_info(&slots[i].player, &slots[i].info));
        ended += slots[i].info.state == KOSDEC_ADX_PLAYER_SOURCE_END;
    }
    if(!game->voice_started && slots[0].info.state == KOSDEC_ADX_PLAYER_PLAYING) {
        CHECK(!kosdec_adx_player_start(&slots[1].player));
        game->voice_started = true;
    }
    game->finished = ended == CHANNELS;
    return 0;
}

static uint64_t clock_us(void *context) {
    (void)context;
    return timer_us_gettime64();
}

/* Timer visits must never advance a VBlank-based clock. */
static void verify_clock(struct kosdec_adx_auto *service) {
    struct kosdec_adx_compat_service compat;
    struct kosdec_adx_compat_title title;
    struct kosdec_adx_compat_config config = {.clock_us = clock_us};
    struct kosdec_adx_auto_status status;
    CHECK(!kosdec_adx_compat_service_init(&compat, &title, 1, &config));
    CHECK(!kosdec_adx_compat_enable_vsync_clock(&compat));
    CHECK(!kosdec_adx_auto_start(service, kosdec_adx_auto_compat, &compat, 2));
    thd_sleep(120);
    CHECK(!kosdec_adx_auto_call(service, NULL, NULL, &status));
    CHECK(status.fields && status.timers && !status.failures);
    CHECK(!kosdec_adx_auto_stop(service, &status));
    uint32_t count;
    CHECK(!kosdec_adx_compat_get_vsync_count(&compat, &count) && count == status.fields);
    printf("MEDIA clock fields=%lu timers=%lu\n", (unsigned long)count, (unsigned long)status.timers);
}

int main(void) {
    void *adx, *sfd = NULL;
    ssize_t adx_len = fs_load("/cd/av.adx", &adx);
    ssize_t sfd_len = MEDIA_DISC ? 0 : fs_load("/cd/av.sfd", &sfd);
    CHECK(adx_len > 0 && (MEDIA_DISC || sfd_len > 0));
    CHECK(!snd_stream_init_ex(2, 32768));
    struct kosdec_sfd_system system = {0};
    CHECK(!kosdec_sfd_system_init(&system));
    const struct kosdec_sfd_playback_config movie = {
        .title = {.video_coded_bytes = 65536, .picture_slots = 6, .expose_audio = true,
                  .input_queue_bytes = MEDIA_DISC ? 32768 : 0,
                  .audio_stream_id = MEDIA_TRACK ? 0xc1 : 0xc0},
        .audio_coded_bytes = 16384, .pcm_frames = 16384, .ring_frames = 8192,
        .cadence = KOSDEC_SFD_VSYNC_VGA
    };
    struct kosdec_sfd_workspace_requirements work;
    CHECK(kosdec_sfd_playback_measure(&movie, &work));
    struct kosdec_sfd_title_storage area = {.memory = malloc(work.bytes), .bytes = work.bytes};
    struct kosdec_sfd_playback_parts parts;
    CHECK(kosdec_sfd_playback_workspace_init(&area, &movie, NULL, &parts));
    if(MEDIA_DISC) {
        static alignas(32) uint8_t staging[32768];
        size_t bytes = kosdec_sfd_disc_file_workspace_size();
        sfd = malloc(bytes);
        CHECK(sfd);
        struct kosdec_sfd_disc_file *file =
            kosdec_sfd_disc_file_init(sfd, bytes, staging, sizeof(staging), 2000);
        CHECK(file && kosdec_sfd_player_start_disc_file(parts.title.player, file,
            "/cd/av.sfd") == KOSDEC_SFD_PLAYER_OK);
    } else
        CHECK(kosdec_sfd_player_start_memory(parts.title.player, sfd, sfd_len) == KOSDEC_SFD_PLAYER_OK);
    kosdec_adx_stream_init(&music, read_music, adx, adx_len, false);
    memcpy(speech, silent, 26);
    speech[14] = 11025 >> 8;
    speech[15] = 11025 & 255;
    for(unsigned n = 0; n < BLOCKS; ++n)
        memcpy(speech + 26 + n * 14, silent + 26, 14);
    memcpy(speech + 26 + BLOCKS * 14, silent + 40, sizeof(silent) - 40);

    struct kosdec_adx_group group;
    struct kosdec_adx_group_entry entries[CHANNELS];
    CHECK(!kosdec_adx_group_init(&group, entries, CHANNELS));
    fiber_service_executor_t *executor = fiber_service_executor_create_ex(KFIBER_ATTACH_MATH_CONTEXT);
    CHECK(executor);
    for(unsigned i = 0; i < CHANNELS; ++i) {
        struct slot *s = slots + i;
        struct kosdec_adx_player_config config = {
            .pcm = s->pcm, .pcm_samples = 2 * CAPACITY, .capacity = CAPACITY,
            .scratch = s->scratch, .scratch_samples = SOUND / 2 + 1, .sound_bytes = SOUND,
            .stack = s->stack, .stack_bytes = sizeof(s->stack),
            .transfer_timeout_ms = 2000, .prefill_timeout_ms = 4000
        };
        CHECK(!kosdec_adx_worker_register(&s->worker, executor, s->stack, sizeof(s->stack)));
        if(!i)
            CHECK(!kosdec_adx_player_init(&s->player, &music, NULL, &config));
        else {
            size_t bytes = kosdec_ahx_stream_workspace_size();
            s->storage = malloc(bytes);
            s->voice = kosdec_ahx_stream_init(s->storage, bytes);
            CHECK(kosdec_ahx_stream_start(s->voice, read_voice, speech, sizeof(speech)));
            CHECK(!kosdec_ahx_player_init(&s->player, s->voice, &config));
        }
        CHECK(!kosdec_adx_player_bind_worker(&s->player, &s->worker));
        CHECK(!kosdec_adx_group_add(&group, &s->player, &s->id));
    }
    CHECK(!fiber_service_executor_start(executor, NULL));
    /* A cutscene owns sound until the movie has drained and released
       its device. Only the optional stress build overlaps these phases. */
    if(MEDIA_STRESS) {
        for(unsigned i = 0; i < CHANNELS; ++i)
            CHECK(!kosdec_adx_player_start(&slots[i].player));
    }
    struct kosdec_adx_auto service = {0};
    struct kosdec_adx_auto_status status = {0};
    struct kosdec_sfd_auto playback = {&system, parts.playback};
    struct movie_probe probe = {.parts = &parts};
    uint64_t deadline = timer_ms_gettime64() + 10000;
    struct kosdec_adx_group_result result;
    if(!MEDIA_STRESS)
        CHECK(!kosdec_adx_auto_start(&service, kosdec_sfd_auto_playback, &playback, 2));
    while(!probe.finished) {
        CHECK(timer_ms_gettime64() < deadline);
        if(MEDIA_STRESS) {
            CHECK(!kosdec_sfd_system_service_group(&system, parts.playback, &group, 3, &result));
            CHECK(!result.first_error && result.visited == 7);
            CHECK(!observe_movie(&probe));
        } else {
            CHECK(!kosdec_adx_auto_call(&service, observe_movie, &probe, &status));
            CHECK(!status.first_error);
        }
        thd_sleep(MEDIA_STRESS ? 2 : 12);
    }
    if(!MEDIA_STRESS) {
        CHECK(!kosdec_adx_auto_stop(&service, &status));
        CHECK(status.fields && status.timers && !status.failures);
    }
    printf("MEDIA movie=%lu pictures=%u stress=%d fields=%lu timers=%lu\n",
           (unsigned long)probe.frames, probe.pictures, MEDIA_STRESS,
           (unsigned long)status.fields, (unsigned long)status.timers);
    CHECK(probe.checked_format && probe.pictures == 6 && probe.frames == (MEDIA_TRACK ? 16001 : 22051));
    CHECK(!kosdec_sfd_playback_destroy(&parts, 2000));
    CHECK(!kosdec_sfd_system_finish(&system));
    free(area.memory);
    free(sfd);

    /* Start dialogue only after music is live. */
    struct game_probe game = {.voice_started = MEDIA_STRESS};
    CHECK(!kosdec_adx_auto_start(&service, kosdec_adx_auto_group, &group, 2));
    CHECK(kosdec_adx_auto_start(&service, kosdec_adx_auto_group, &group, 2) < 0 && errno == EBUSY);
    if(!MEDIA_STRESS)
        CHECK(!kosdec_adx_auto_call(&service, start_music, &service, NULL));
    deadline = timer_ms_gettime64() + 10000;
    while(!game.finished) {
        CHECK(timer_ms_gettime64() < deadline);
        /* The game misses several display fields between observations. */
        thd_sleep(80);
        CHECK(!kosdec_adx_auto_call(&service, observe_game, &game, &status));
        CHECK(!status.first_error);
    }
    CHECK(!kosdec_adx_auto_stop(&service, &status));
    CHECK(!status.failures && status.fields && status.timers);
    printf("MEDIA game fields=%lu timers=%lu\n",
           (unsigned long)status.fields, (unsigned long)status.timers);
    for(unsigned i = 0; i < CHANNELS; ++i) {
        const struct kosdec_adx_player_info *info = &slots[i].info;
        printf("slot %u state=%d channels=%u samples=%lu starved=%lu\n", i, info->state, info->channels,
            (unsigned long)info->source_frames, (unsigned long)info->starvations);
        CHECK(info->state == KOSDEC_ADX_PLAYER_SOURCE_END && !info->starvations);
        CHECK(info->decoder == KOSDEC_ADX_DONE && info->sample_rate == (i ? 22050u : 44100u));
        CHECK(info->source_frames == (i ? 11025 : 22051));
    }
    CHECK(!kosdec_adx_group_stop_all(&group, 2000, &result));
    for(unsigned i = 0; i < CHANNELS; ++i) {
        struct slot *s = slots + i;
        CHECK(!kosdec_adx_group_remove(&group, s->id, &s->info));
        if(s->voice) kosdec_ahx_stream_stop(s->voice);
        free(s->storage);
    }
    CHECK(!kosdec_adx_group_finish(&group));
    CHECK(!fiber_service_executor_destroy(executor));
    free(adx);
    verify_clock(&service);
    /* Retain stopped device allocations until the test session ends. */
    puts("MEDIA PASS");
    for(;;) thd_sleep(500);
}

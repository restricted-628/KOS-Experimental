#include <assert.h>
#include <errno.h>
#include <dc/sound/cache.h>
#include <dc/sound/scene.h>

static uint32_t token = 7, available = 96, evicted;
static int reject;

int snd_mem_get_status(snd_mem_status_t *status) {
    *status = (snd_mem_status_t){.initialized = true, .pool_size = 96, .largest_free = available};
    return 0;
}

uint32_t snd_mem_malloc(size_t size) {
    static uint32_t base = 1024;
    assert(size <= available && size == 32);
    available -= size;
    return base += size;
}

int snd_mem_free_checked(uint32_t address) {
    assert(address);
    if(reject)
        return -1;
    available += 32;
    return 0;
}

static void notify(void *user, uint32_t id) {
    assert(!user);
    evicted = id;
}

int snd_port_playback_get_state(snd_port_t port, uint32_t timeout,
                                snd_port_playback_state_t *state) {
    assert(timeout);
    *state = (snd_port_playback_state_t){.port = port, .session = 2, .start_token = token};
    return 0;
}

int snd_port_playback_get_total_frames(snd_port_t port, uint32_t timeout, uint32_t *frames) {
    assert(port == 3 && timeout);
    *frames = 100;
    return 0;
}

static uint64_t group_mask;
static snd_channel_config_t mixed[64];

int snd_channels_start_sync(uint64_t mask) {
    group_mask = mask;
    return 0;
}

int snd_channels_stop_sync(uint64_t mask) {
    assert(group_mask == mask);
    group_mask = 0;
    return 0;
}

int snd_channel_update(unsigned channel, const snd_channel_config_t *config, uint32_t fields) {
    if(fields != SND_CHANNEL_UPDATE_FILTER) {
        assert(fields == (SND_CHANNEL_UPDATE_VOLUME | SND_CHANNEL_UPDATE_PAN |
                          SND_CHANNEL_UPDATE_FREQUENCY));
        mixed[channel] = *config;
        return 0;
    }
    assert(channel == 63);
    assert(config->filter.level[4] == 300 && config->routing.effect_channel == 5);
    return 0;
}

int snd_stream_update(snd_stream_hnd_t stream, const snd_stream_config_t *config, uint32_t fields) {
    if(stream == 12) {
        assert(fields == SND_CHANNEL_UPDATE_VOLUME && config->channels == 2);
        assert(config->channel[0].volume == 128 && config->channel[1].volume == 64);
        return 0;
    }
    assert(stream == 2 && fields == SND_CHANNEL_UPDATE_PAN);
    assert(config->channel[0].pan == 80 && config->channel[1].pan == 100);
    return 0;
}

static void dispatch(void *user, const snd_event_t *e) {
    assert(e->position == e->observed && e->id == 2);
    ++*(unsigned *)user;
}

void controls(void) {
    snd_cache_entry_t entries[3] = {0};
    snd_cache_t cache = {.entries = entries, .count = 3, .evicted = notify};
    uint32_t addr;
    assert(!snd_cache_alloc(&cache, 1, 12, true, &addr));
    assert(!snd_cache_unpin(&cache, 1));
    assert(!snd_cache_alloc(&cache, 2, 32, false, &addr));
    assert(!snd_cache_alloc(&cache, 3, 31, false, &addr));
    assert(snd_cache_free(&cache, 3) < 0 && errno == EBUSY);
    assert(snd_cache_alloc(&cache, 4, 32, false, &addr) < 0 && !evicted);
    assert(!snd_cache_unpin(&cache, 2) && !snd_cache_unpin(&cache, 3));
    assert(snd_cache_recoverable(&cache) == 64);
    assert(!snd_cache_pin(&cache, 2, &addr) && !snd_cache_unpin(&cache, 2));
    reject = 1;
    assert(snd_cache_alloc(&cache, 4, 32, false, &addr) < 0 && !evicted);
    reject = 0;
    assert(!snd_cache_alloc(&cache, 4, 32, false, &addr) && evicted == 3);
    assert(!snd_cache_unpin(&cache, 4));
    assert(!snd_cache_free(&cache, 1) && !snd_cache_free(&cache, 2));
    assert(!snd_cache_free(&cache, 4) && available == 96);

    snd_control_point_t table[] = {{0, 48000, 200, 255, 60, 15, 0},
                                   {100, 32000, 400, 1, 100, 1, 14}};
    snd_control_point_t p[2];
    assert(!snd_control_eval(table, 2, 50, p));
    assert(p->hz == 40000 && p->send == 7 && p->volume == 128);
    snd_channel_config_t cfg = {.routing.effect_channel = 5};
    assert(!snd_control_channel(63, &cfg, p, SND_CHANNEL_UPDATE_FILTER));
    snd_stream_config_t stream = {.channels = 2};
    p[1] = table[1];
    assert(snd_control_stream(2, &stream, p, SND_CHANNEL_UPDATE_PAN) < 0);
    p[1].hz = p->hz;
    assert(!snd_control_stream(2, &stream, p, SND_CHANNEL_UPDATE_PAN));
    table[1].key = 0;
    assert(snd_control_eval(table, 2, 50, p) < 0);

    const snd_group_voice_t voices[] = {{20000, 1, 4, 200, 0}, {40000, 63, 4, 100, 230},
                                        {12000, 3, 2, 100, 20}};
    snd_group_t group;
    assert(!snd_group_bind(&group, 4, voices, 3));
    assert(!snd_group_start(&group) && group_mask == ((UINT64_C(1) << 63) | 2));
    snd_group_mix_t mix = {32768, 100, 1};
    assert(!snd_group_fade(&group, 100, &mix, 200));
    assert(!snd_group_service(&group, 200));
    assert(mixed[1].volume == 100 && mixed[1].pan == 50 && mixed[1].sample_rate == 15000);
    assert(!mixed[3].sample_rate && mixed[63].pan == 255);
    mix = (snd_group_mix_t){65536, -200, 255};
    assert(!snd_group_fade(&group, 200, &mix, 200));
    assert(!snd_group_service(&group, 200) && mixed[1].volume == 100);
    assert(snd_group_service(&group, 400) == 1 && mixed[1].pan == 0 && mixed[63].pan == 30);
    assert(!snd_group_stop(&group) && !group_mask);

    snd_events_t q = {0};
    snd_marker_t markers[] = {{20, 1}, {100, 2}, {150, 3}};
    snd_marker_cursor_t cursor;
    assert(!snd_markers_arm(&cursor, 3, 2, token, markers, 3));
    assert(!snd_markers_poll(&q, &cursor, 10) && q.count == 2);
    assert(!snd_markers_poll(&q, &cursor, 10) && q.count == 2);
    ++token;
    assert(snd_markers_poll(&q, &cursor, 10) < 0 && errno == ESTALE);
    assert(snd_markers_update(&q, &cursor, 3, 2, 7, 60) < 0);
    snd_event_t e;
    assert(snd_event_take(&q, &e) == 1 && e.id == 1 && e.observed == 100);
    unsigned done = 0;
    assert(snd_events_dispatch(&q, 4, dispatch, &done) == 1 && done == 1);
    for(unsigned i = 0; i < SND_EVENTS_CAPACITY; ++i)
        assert(!snd_event_post(&q, &e));
    assert(!snd_markers_update(&q, &cursor, 3, 2, 7, 151) && q.dropped == 1);
}

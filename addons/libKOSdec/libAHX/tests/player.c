/* Shared voice, PCM wrap, padding, provider wait, replay and cancellation. */
#include <kosdec/ahx_player.h>
#include <kosdec/adx_group.h>
#include "player_mock.h"
#include "silent.h"
#include <assert.h>
#include <stdalign.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct input {
    uint8_t data[sizeof(silent)];
    bool wait;
    unsigned calls;
};
static enum kosdec_ahx_read_status read_voice(void *ctx, uint64_t offset,
    void *dst, size_t capacity, size_t *bytes) {
    struct input *input = ctx;
    unsigned n = __atomic_add_fetch(&input->calls, 1, __ATOMIC_RELAXED);
    if(input->wait || n % 3 == 1)
        return KOSDEC_AHX_READ_AGAIN;
    *bytes = capacity < 7 ? capacity : 7;
    assert(offset + *bytes <= sizeof(input->data));
    memcpy(dst, input->data + offset, *bytes);
    return KOSDEC_AHX_READ_BYTES;
}

int main(void) {
    mock_reset();
    alignas(32) uint8_t stack[16384];
    alignas(32) int16_t pcm[1024], scratch[257];
    struct kosdec_adx_worker worker = {0};
    struct kosdec_adx_player player;
    struct kosdec_adx_player_config config = {
        .pcm = pcm, .pcm_samples = 1024, .capacity = 512,
        .scratch = scratch, .scratch_samples = 257, .sound_bytes = 512,
        .stack = stack, .stack_bytes = sizeof(stack),
        .transfer_timeout_ms = 2000, .prefill_timeout_ms = 2000
    };
    struct kosdec_adx_group group;
    struct kosdec_adx_group_entry entry;
    struct kosdec_adx_group_result result;
    struct kosdec_adx_player_info info;
    uint64_t id;
    fiber_service_executor_t *executor = fiber_service_executor_create();
    assert(executor && !kosdec_adx_worker_register(&worker, executor, stack, sizeof(stack)));
    assert(!fiber_service_executor_start(executor, NULL));
    assert(!kosdec_adx_group_init(&group, &entry, 1));
    size_t size = kosdec_ahx_stream_workspace_size();
    void *storage = malloc(size);
    struct kosdec_ahx_stream *voice = kosdec_ahx_stream_init(storage, size);
    assert(voice);
    for(unsigned pass = 0; pass < 4; ++pass) {
        struct input input = {.wait = pass == 2};
        memcpy(input.data, silent, sizeof(silent));
        input.data[14] = 4;
        input.data[15] = 1; /* 1025 valid frames, 127 padded. */
        if(pass == 3) input.data[4] = 0x11;
        assert(kosdec_ahx_stream_start(voice, read_voice, &input, sizeof(silent)));
        if(!pass || pass == 3) {
            assert(!kosdec_ahx_player_init(&player, voice, &config));
            assert(!kosdec_adx_player_bind_worker(&player, &worker));
            assert(!kosdec_adx_group_add(&group, &player, &id));
            assert(!kosdec_adx_player_start(&player));
        } else {
            assert(!kosdec_ahx_player_bind(&player, voice));
        }
        for(unsigned step = 0;; ++step) {
            assert(step < 4000);
            int rc = kosdec_adx_group_poll(&group, 1, &result);
            assert(!kosdec_adx_player_get_info(&player, &info));
            if(pass == 3 && rc) {
                assert(result.failed == 1 && info.decoder == KOSDEC_ADX_UNSUPPORTED);
                break;
            }
            assert(!rc && result.visited == 1);
            if(pass == 2 && __atomic_load_n(&input.calls, __ATOMIC_RELAXED))
                break;
            if(info.state == KOSDEC_ADX_PLAYER_SOURCE_END) {
                assert(pass < 2 && info.decoder == KOSDEC_ADX_DONE && info.sample_rate == 22050);
                assert(info.source_frames == 1025 && mock_frames == (pass + 1) * 1025);
                assert(!kosdec_adx_player_release_source(&player));
                break;
            }
            mock_pause();
        }
        if(pass >= 2) {
            assert(!kosdec_adx_group_stop_all(&group, 2000, &result));
            assert(!kosdec_adx_group_remove(&group, id, &info));
            assert(!worker.owner && !worker.job);
        }
        kosdec_ahx_stream_stop(voice);
        if(pass == 2) mock_reset();
    }
    assert(!kosdec_adx_group_finish(&group));
    assert(!fiber_service_executor_destroy(executor));
    free(storage);
    puts("AHX shared player PASS");
}

/* KallistiOS ##version##
   Fade a second stem in and out without restarting either track. */
#include <kos.h>
#include <dc/sound/stems.h>
#include <dc/sound/mixer.h>
#include <dc/sound/record.h>
#include <dc/sound/stream.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "sounds.h"
#include "cues.h"
#include "markers.h"

#define BUFFER_BYTES 16384
static snd_pack_t pack;
static snd_recorder_t recorder;
static uint8_t preview[44 + 4096 * 4];
static _Alignas(32) uint8_t staging[sizeof(sounds_data)];
static snd_asset_t chord;
static snd_stems_t stems;
static snd_mixer_t mixer;
static snd_engine_t engine;
static const snd_control_point_t revs[] = {
    {800, 11025, 2047, 80, 64, 15, 0},
    {4000, 33075, 8191, 45, 192, 15, 0}
};
static const snd_engine_layer_t layers[] = {
    {SND_CUE_HIT, revs, 2, {0}},
    {SND_CUE_HIT, revs, 2, {.semitones=7, .cents=5, .pan=-32}}
};
static snd_mix_voice_t voices[4];
static snd_events_t events;
static snd_bus_t bus;
static uint8_t scratch[4096];
static _Alignas(32) int16_t pcm[BUFFER_BYTES];

/* Replace this reader with snd_slice_read for a file or archive range. */
static int read_pack(void *user, uint32_t offset, void *dst, size_t bytes) {
    (void)user;
    memcpy(dst, sounds_data + offset, bytes);
    return 0;
}

static int read_asset(void *user, uint32_t offset, void *dst, size_t bytes) {
    const snd_asset_t *asset = user;
    if(offset > asset->bytes || bytes > asset->bytes - offset) {
        errno = EIO;
        return -1;
    }
    memcpy(dst, asset->data + offset, bytes);
    return 0;
}

static void *refill(snd_stream_hnd_t stream, int bytes, int *received) {
    snd_bus_t *group = snd_stream_get_userdata(stream);
    *received = 0;
    if(bytes > 0 && (size_t)bytes <= sizeof(pcm)) {
        int frames = snd_bus_render(group, pcm, NULL, bytes / 4);
        /* Only the memory sink runs in this refill. Finalize on the owner. */
        if(frames > 0 && recorder.frames < recorder.limit) {
            unsigned left = recorder.limit - recorder.frames;
            unsigned n = (unsigned)frames < left ? (unsigned)frames : left;
            if(snd_recorder_pcm(&recorder, pcm, n) != (int)n)
                return pcm;
        }
        if(frames > 0)
            *received = frames * 4;
    }
    return pcm;
}

int main(void) {
    snd_stream_config_t cfg;
    int result = 1;
    snd_loader_t *loader = NULL;
    if(snd_loader_start_project(&loader, &pack, staging, sizeof(staging), sounds_size,
                        read_pack, NULL, 4096))
        return 1;
    int loaded;
    while(!(loaded = snd_loader_poll(&loader)))
        thd_sleep(1);
    if(loaded < 0) {
        while(loader && snd_loader_cancel(&loader))
            thd_sleep(10);
        return 1;
    }
    printf("Pack loaded %lu bytes\n", (unsigned long)pack.size);
    if(snd_pack_get(&pack, SND_CUE_CHORD, &chord) ||
       snd_stems_open(&stems, read_asset, &chord, chord.bytes, scratch, sizeof(scratch)) ||
       snd_stems_mix(&stems, 2, 0, 128, 0) || snd_stems_marker(&stems, 0) ||
       snd_mixer_init(&mixer, voices, 4, stems.rate, 1, &events) ||
       snd_recorder_memory(&recorder, stems.rate, 2, preview, sizeof(preview)) ||
       snd_stream_config_init(&cfg) || snd_stream_init_ex(2, BUFFER_BYTES))
        return 1;
    if(snd_bus_open(&bus, &mixer, &stems) ||
       snd_engine_start(&engine, &mixer, &pack, layers, 2, 1, 800))
        goto shutdown;
    stems.loop = true;
    cfg.sample_rate = stems.rate;
    cfg.channels = 2;
    cfg.channel[0].pan = 0;
    cfg.channel[1].pan = 255;
    snd_stream_hnd_t stream = snd_stream_alloc(refill, BUFFER_BYTES);
    if(stream == SND_STREAM_INVALID)
        goto shutdown;
    snd_stream_set_userdata(stream, &bus);
    if(snd_stream_start_ex(stream, &cfg))
        goto destroy;
    uint64_t start = timer_ms_gettime64();
    unsigned step = 0;
    while(timer_ms_gettime64() - start < 6000) {
        if(step < 5 && timer_ms_gettime64() - start >= 1000 * (step + 1)) {
            if(snd_bus_mix(&bus, step % 2 ? 255 : 200, 128, stems.rate / 4) ||
               snd_engine_update(&engine, 800 + 800 * step, stems.rate / 2))
                goto destroy;
            if(snd_stems_mix(&stems, 2, step % 2 ? 0 : 255, 200, stems.rate / 2))
                goto destroy;
            uint32_t key = snd_mixer_cue(&mixer, &pack, SND_CUE_HIT, 1);
            const snd_control_point_t source = {0, 33075, 8191, 140, 128, 15, 0};
            snd_control_point_t position;
            if(!key || snd_mixer_markers(&mixer, key, snd_markers_HIT,
                                          sizeof(snd_markers_HIT) / sizeof(snd_markers_HIT[0])) ||
               snd_spatial_project(&source, (int)step * 60 - 120, step, 10, &position) < 0 ||
               snd_mixer_control(&mixer, key, &position, 0) ||
               snd_mixer_stop(&mixer, key, 4410))
                goto destroy;
            ++step;
        }
        if(snd_stream_poll_ex(stream) < 0)
            goto destroy;
        thd_sleep(5);
    }
    snd_stream_status_t status;
    if(snd_stream_get_status(stream, &status))
        goto destroy;
    printf("Rendered starts=%lu position=%lu played=%llu source=%llu polls=%lu underruns=%lu active=%d/%d\n",
           (unsigned long)stems.hits, (unsigned long)stems.position,
           (unsigned long long)status.played_bytes, (unsigned long long)status.source_bytes,
           (unsigned long)status.polls, (unsigned long)status.underruns,
           status.channel_playing[0], status.channel_playing[1]);
    printf("Mixer starts=%lu markers=%u errors=%lu borrows=%lu\n",
           (unsigned long)mixer.generation, events.count, (unsigned long)mixer.errors,
           (unsigned long)pack.borrows);
    if(events.count != 10 || events.dropped || mixer.errors || stems.hits < 5 ||
       !status.played_bytes || status.underruns) {
        puts("Stream progress check failed");
        goto destroy;
    }
    /* Consume events in the owner thread, outside the refill callback.
       3307 source frames at 1.5x cross the midpoint at output frame 2205. */
    for(unsigned i = 0; i < step; ++i) {
        snd_event_t start_event, midpoint;
        if(snd_event_take(&events, &start_event) != 1 ||
           snd_event_take(&events, &midpoint) != 1 ||
           start_event.source != SND_CUE_HIT || midpoint.source != SND_CUE_HIT ||
           start_event.id != 0 || midpoint.id != 1 ||
           start_event.generation != midpoint.generation ||
           midpoint.position - start_event.position != 2205) {
            puts("Marker timing check failed");
            goto destroy;
        }
    }
    puts("Cue timing passed");
    if(snd_recorder_finish(&recorder) || recorder.frames != 4096 ||
       memcmp(preview, "RIFF", 4) || memcmp(preview + 36, "data\0\x40\0\0", 8))
        goto destroy;
    puts("Recorded 4096 stereo frames to WAV");
    result = snd_stream_stop_ex(stream, 1000) != 0;
    if(!result)
        puts("Stream stopped");
destroy:
    if(snd_stream_destroy_ex(stream, 1000)) {
        perror("stream still owns buffers");
        for(;;)
            thd_sleep(1000);
    }
shutdown:
    snd_stream_shutdown();
    snd_engine_stop(&engine, 0);
    snd_bus_stop(&bus);
    snd_pack_release(&chord);
    snd_pack_unmount(&pack);
    return result;
}

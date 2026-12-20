/* KallistiOS ##version##
   Fade a second stem in and out without restarting either track. */
#include <kos.h>
#include <dc/sound/stems.h>
#include <dc/sound/mixer.h>
#include <dc/sound/stream.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "sounds.h"
#include "cues.h"

#define BUFFER_BYTES 16384
static snd_pack_t pack;
static _Alignas(32) uint8_t staging[sizeof(sounds_data)];
static snd_asset_t chord;
static snd_stems_t stems;
static snd_mixer_t mixer;
static snd_mix_voice_t voices[4];
static snd_events_t events;
static int16_t shots[512];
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
    snd_stems_t *s = snd_stream_get_userdata(stream);
    *received = 0;
    if(bytes > 0 && (size_t)bytes <= sizeof(pcm)) {
        int frames = snd_stems_render(s, pcm, bytes / 4);
        for(int pos=0; pos<frames; ) {
            int n = frames-pos > 256 ? 256 : frames-pos;
            if(snd_mixer_render(&mixer, shots, NULL, n) != n)
                return pcm;
            for(int i=0; i<n*2; ++i) {
                int sample = pcm[pos*2+i] + shots[i];
                pcm[pos*2+i] = sample < -32768 ? -32768 : sample > 32767 ? 32767 : sample;
            }
            pos += n;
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
    if(snd_loader_start(&loader, &pack, staging, sizeof(staging), sounds_size,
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
       snd_stream_config_init(&cfg) || snd_stream_init_ex(2, BUFFER_BYTES))
        return 1;
    stems.loop = true;
    cfg.sample_rate = stems.rate;
    cfg.channels = 2;
    cfg.channel[0].pan = 0;
    cfg.channel[1].pan = 255;
    snd_stream_hnd_t stream = snd_stream_alloc(refill, BUFFER_BYTES);
    if(stream == SND_STREAM_INVALID)
        goto shutdown;
    snd_stream_set_userdata(stream, &stems);
    if(snd_stream_start_ex(stream, &cfg))
        goto destroy;
    uint64_t start = timer_ms_gettime64();
    unsigned step = 0;
    while(timer_ms_gettime64() - start < 6000) {
        if(timer_ms_gettime64() - start >= 1000 * (step + 1)) {
            if(snd_stems_mix(&stems, 2, step % 2 ? 0 : 255, 200, stems.rate / 2))
                goto destroy;
            uint32_t key = snd_mixer_cue(&mixer, &pack, SND_CUE_HIT, 1);
            snd_mix_settings_t settings = {33075, 140, step % 2 ? 32 : 224, 0};
            if(!key || snd_mixer_marker(&mixer,key,0,step) ||
               snd_mixer_set(&mixer,key,&settings,0) || snd_mixer_stop(&mixer,key,4410))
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
    if(events.count < 5 || mixer.errors || stems.hits < 5 || !status.played_bytes || status.underruns) {
        puts("Stream progress check failed");
        goto destroy;
    }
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
    snd_mixer_stop_all(&mixer);
    snd_pack_release(&chord);
    snd_pack_unmount(&pack);
    return result;
}

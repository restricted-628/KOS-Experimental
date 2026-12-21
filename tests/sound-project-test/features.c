#include <assert.h>
#include <errno.h>
#include <string.h>
#include <dc/sound/record.h>
#include <dc/sound/mixer.h>
#include "cues.h"

static uint8_t image[44 + 600 * 2];
static int budget;

static ptrdiff_t write_some(void *user, uint32_t pos, const void *data, size_t n) {
    assert(user == image && pos <= sizeof(image) && n <= sizeof(image) - pos);
    if(budget < 0) return -1;
    if(!budget) return 0;
    if(n > 13) n = 13;
    if(n > (unsigned)budget) n = budget;
    memcpy(image + pos, data, n);
    budget -= n;
    return n;
}

static void recording(void) {
    snd_recorder_t r;
    memset(&r, 0xa5, sizeof(r));
    snd_recorder_init(&r);
    int16_t samples[600];
    for(int i = 0; i < 600; ++i) samples[i] = i - 300;
    assert(snd_recorder_memory(&r, 8000, 1, image, 43) < 0);
    assert(!snd_recorder_open(&r, 8000, 1, write_some, image, sizeof(image)));
    assert(snd_recorder_memory(&r, 8000, 1, image, sizeof(image)) < 0 && errno == EBUSY);
    assert(snd_recorder_pcm(&r, samples, 600) < 0 && errno == EAGAIN);
    budget = 49;
    assert(snd_recorder_pcm(&r, samples, 600) == 256);
    assert(!snd_recorder_pause(&r, true));
    assert(snd_recorder_pcm(&r, samples, 1) < 0 && errno == EBUSY);
    assert(!snd_recorder_pause(&r, false));
    budget = -1;
    assert(snd_recorder_flush(&r) < 0 && errno == EIO);
    budget = sizeof(image) - 49 + 7;
    assert(snd_recorder_pcm(&r, samples + 256, 344) == 344);
    assert(snd_recorder_finish(&r) < 0 && errno == EAGAIN);
    assert(r.state == SND_RECORD_FINISHING && r.offset == 7);
    assert(snd_recorder_pcm(&r, samples, 1) < 0);
    budget = 37;
    assert(!snd_recorder_finish(&r) && !snd_recorder_finish(&r) && !budget);
    assert(!memcmp(image + 44, samples, sizeof(samples)));
    assert(!memcmp(image, "RIFF\xd4\x04\0\0WAVEfmt ", 16));
    assert(!memcmp(image + 36, "data\xb0\x04\0\0", 8));

    const uint8_t ulaw[] = {0,128,127,255,126,254,1,2};
    const int16_t decoded[] = {-32124,32124,0,0,-8,8};
    assert(!snd_recorder_memory(&r, 44100, 2, image, 59));
    assert(snd_recorder_ulaw(&r, ulaw, 4) == 3);
    assert(snd_recorder_ulaw(&r, ulaw, 1) < 0 && errno == ENOSPC);
    assert(!snd_recorder_finish(&r) && !memcmp(image + 44, decoded, sizeof(decoded)));
    assert(image[22] == 2 && image[32] == 4 && image[40] == 12);

    FILE *file = tmpfile();
    uint8_t copy[56];
    assert(file && !snd_recorder_file(&r, 44100, 2, file));
    assert(snd_recorder_pcm(&r, decoded, 3) == 3 && !snd_recorder_finish(&r));
    assert(ftell(file) == sizeof(copy));
    rewind(file);
    assert(fread(copy, 1, sizeof(copy), file) == sizeof(copy));
    assert(!memcmp(copy, image, sizeof(copy)));
    fclose(file);
    assert(!snd_recorder_memory(&r, 8000, 1, image, sizeof(image)));
    snd_recorder_abort(&r);
    assert(!r.user && !r.write_at && snd_recorder_finish(&r) < 0);
}

static void units(snd_pack_t *pack) {
    snd_asset_t assets[3] = {0};
    snd_pack_request_t requests[] = {
        {SND_CUE_KIT, SND_ASSET_ABK}, {SND_CUE_SONG, SND_ASSET_ASQ},
        {SND_CUE_FX0, SND_ASSET_WAVE}
    };
    assert(snd_pack_get_set(pack, requests, assets, 3) < 0 && !pack->borrows);
    requests[2].type = SND_ASSET_DSP;
    assert(!snd_pack_get(pack, SND_CUE_PING, assets + 2));
    assert(snd_pack_get_set(pack, requests, assets, 3) < 0 && pack->borrows == 1);
    assert(!snd_pack_release(assets + 2));
    assert(!snd_pack_get_set(pack, requests, assets, 3) && pack->borrows == 3);
    assert(snd_pack_unmount(pack) < 0 && errno == EBUSY);
    assert(!snd_pack_release_set(pack, assets, 3) && !pack->borrows);
    assert(snd_pack_release_set(pack, assets, 3) < 0);
}

static void engines(snd_pack_t *pack) {
    const snd_control_point_t table[] = {
        {0, 22050, 4095, 255, 0, 15, 15},
        {2000, 44100, 8191, 255, 255, 0, 15}
    };
    snd_engine_layer_t layers[] = {
        {SND_CUE_PING, table, 2, {0}},
        {SND_CUE_SONG, table, 2, {.pan=255, .cutoff=4096, .send=-15}}
    };
    snd_mixer_t mixer;
    snd_mix_voice_t voices[2];
    snd_engine_t e = {0}, other = {0};
    int16_t out[32], send[32];
    assert(!snd_mixer_init(&mixer, voices, 2, 22050, 1, NULL));
    assert(snd_engine_start(&e, &mixer, pack, layers, 2, 1, 0) < 0);
    assert(!pack->borrows && !e.mixer && !voices[0].active);
    layers[1].cue = SND_CUE_PING;
    assert(!snd_engine_start(&e, &mixer, pack, layers, 2, 1, 0));
    assert(snd_engine_start(&other, &mixer, pack, layers, 1, 2, 0) < 0 && errno == ENOSPC);
    assert(pack->borrows == 2 && !mixer.stolen);
    assert(snd_mixer_render(&mixer, out, send, 1) == 1);
    assert(out[0] == 50 && out[1] == 100 && send[0] == 50 && send[1] == 0);
    assert(!snd_engine_update(&e, 2000, 3));
    assert(snd_mixer_render(&mixer, out, send, 4) == 4);
    assert(!out[6] && !out[7] && !send[6] && send[7] > 0);
    assert(voices[0].wraps && voices[0].rate.value == 131072);
    assert(!snd_engine_stop(&e, 4) && pack->borrows == 2);
    assert(snd_mixer_render(&mixer, out, NULL, 4) == 4 && !pack->borrows);
    assert(!snd_engine_start(&e, &mixer, pack, layers, 2, 1, 0));
    uint32_t replacement = snd_mixer_cue(&mixer, pack, SND_CUE_PING, 2);
    assert(replacement && mixer.stolen == 1);
    assert(snd_engine_update(&e, 2000, 0) < 0 && errno == ESTALE);
    assert(!snd_engine_stop(&e, 0) && pack->borrows == 1);
    assert(snd_mixer_status(&mixer, replacement)->active);
    snd_mixer_stop_all(&mixer);
    assert(!snd_engine_start(&e, &mixer, pack, layers, 2, 1, 0));
    snd_mixer_stop_all(&mixer);
    assert(!snd_mixer_init(&mixer, voices, 2, 22050, 2, NULL));
    assert(snd_mixer_cue(&mixer, pack, SND_CUE_PING, 1));
    assert(snd_engine_update(&e, 2000, 0) < 0 && errno == ESTALE);
    assert(!snd_engine_stop(&e, 0) && pack->borrows == 1);
    assert(!snd_mixer_loop(&mixer, voices[0].token, 0, 3));
    snd_control_point_t low = {0, 22050, 0, 255, 128, 15, 0};
    assert(!snd_mixer_control(&mixer, voices[0].token, &low, 0));
    for(unsigned i = 0; i < 4; ++i) assert(snd_mixer_render(&mixer, out, NULL, 16) == 16);
    assert(out[30] > 0 && out[30] < 5);
    snd_mixer_stop_all(&mixer);
}

static int reads;

static int read_music(void *user, uint32_t offset, void *dst, size_t bytes) {
    if(!reads--) {
        errno = EIO;
        return -1;
    }
    memcpy(dst, (uint8_t *)user + offset, bytes);
    return 0;
}

static void buses(snd_pack_t *pack) {
    snd_asset_t song = {0};
    snd_bus_t bus = {0};
    snd_mixer_t mixer;
    snd_mix_voice_t voice;
    snd_stems_t stems;
    uint8_t scratch[4];
    int16_t pcm[600], fx[600];
    assert(!snd_pack_get(pack, SND_CUE_MIX, &song));
    reads = 1;
    assert(!snd_stems_open(&stems, read_music, (void *)song.data, song.bytes, scratch, 4));
    assert(!snd_mixer_init(&mixer, &voice, 1, 44100, 1, NULL));
    assert(snd_bus_open(&bus, &mixer, &stems) < 0);
    assert(!snd_mixer_init(&mixer, &voice, 1, stems.rate, 2, NULL));
    assert(!snd_bus_open(&bus, &mixer, &stems));
    uint32_t token = snd_mixer_cue(&mixer, pack, SND_CUE_PING, 1);
    assert(token && !snd_mixer_loop(&mixer, token, 0, 3));
    assert(!snd_mixer_set(&mixer, token, &(snd_mix_settings_t){22050,255,128,255}, 0));
    assert(!snd_bus_mix(&bus, 255, 0, 2));
    assert(!snd_bus_pause(&bus, true));
    assert(snd_bus_render(&bus, pcm, fx, 300) == 300 && !pcm[599] && !fx[599]);
    assert(!mixer.rendered && !stems.position && bus.remaining == 2);
    assert(!snd_bus_pause(&bus, false));
    assert(snd_bus_render(&bus, pcm, fx, 3) < 0 && !mixer.rendered);
    reads = 1;
    assert(snd_bus_render(&bus, pcm, fx, 3) == 1 && pcm[0] == 250 && fx[1] == 100);
    assert(mixer.rendered == 1 && stems.position == 1 && bus.remaining == 1);
    reads = 2;
    assert(snd_bus_render(&bus, pcm, fx, 300) == 300);
    assert(pcm[0] == 32767 && pcm[2] == 600 && !pcm[3] && !fx[3]);
    assert(pcm[4] == 100 && pcm[598] == 100 && !pcm[599] && mixer.rendered == 301);
    assert(!snd_bus_stop(&bus) && pack->borrows == 1 && !voice.active);
    assert(!snd_pack_release(&song));
}

static void spatial(void) {
    snd_control_point_t p = {0, 44100, 8191, 255, 128, 15, 0}, out;
    assert(snd_spatial_project(&p, -90, 1, 2, &out) == 0x80);
    assert(out.volume == 128 && out.pan == 0 && out.cutoff == 8191);
    assert(snd_spatial_project(&p, 450, 0, UINT32_MAX, &out) == 0xff);
    assert(out.pan == 255 && out.volume == 255);
    assert(snd_spatial_project(&p, 180, 5, 4, &out) == 0xc0);
    assert(out.cutoff == 4096 && !out.volume);
    assert(snd_spatial_project(&p, 0, 0, 0, &out) < 0 && out.cutoff == 4096);
}

static void maps(void) {
    uint8_t raw[129] = {0}, *p = raw + 1;
    snd_multiunit_t m;
    snd_multiunit_bank_t b;
    memcpy(p, "SMLT", 4);
    p[4] = 2;
    p[8] = 2;
    memcpy(p + 32, "SMSB", 4);
    p[36] = 1;
    p[44] = 32;
    p[48] = 96;
    p[52] = 32;
    memcpy(p + 64, "SPSR", 4);
    p[72] = 32;
    p[76] = 64;
    memset(p + 80, 255, 8);
    memcpy(p + 96, "SMSB", 4);
    assert(!snd_multiunit_open(&m, p, 128));
    assert(!snd_multiunit_bank(&m, 0, &b) && b.data == p + 96 && b.bytes == 32);
    assert(!snd_multiunit_bank(&m, 1, &b) && !b.data && !b.bytes && b.capacity == 64);
    assert(snd_multiunit_bank(&m, 2, &b) < 0 && snd_multiunit_open(&m, p, 127) < 0);
    p[72] = 0;
    assert(snd_multiunit_open(&m, p, 128) < 0);
}

static void speech(void) {
    snd_speech_template_t words[2], query;
    int16_t signal[128 * 16] = {0}, pcm[256];
    uint8_t codes[256], encoded[256];
    unsigned cost;
    uint32_t id;
    for(unsigned i = 0; i < 256; ++i) codes[i] = i;
    assert(!snd_ulaw_decode(pcm, codes, 256));
    assert(!snd_ulaw_encode(encoded, pcm, 256));
    codes[127] = 255; /* negative zero normalizes to positive zero */
    assert(!memcmp(encoded, codes, 256));
    assert(snd_speech_analyze(&query, 0, signal, 2048, 8000, 32) < 0 && errno == ENODATA);
    for(int i = 128; i < 1920; ++i) signal[i] = (i % 8 < 4 ? 1200 : -1200);
    assert(!snd_speech_analyze(words, 12, signal, 2048, 8000, 32) && words[0].count == 14);
    for(int i = 0; i < 2048; ++i) signal[i] = (i % 16 < 8 ? 1200 : -1200);
    assert(!snd_speech_analyze(words + 1, 34, signal, 2048, 8000, 32));
    for(int i = 0; i < 2048; ++i) signal[i] = (i % 8 < 4 ? 2200 : -2200) + 20;
    assert(!snd_speech_analyze(&query, 0, signal, 2048, 8000, 32));
    assert(snd_speech_match(&query, words, 2, 0, &id, &cost) == 1 && id == 12 && !cost);
    assert(!snd_speech_match(&query, words + 1, 1, 0, &id, &cost) && cost);
    words[1] = words[0];
    words[1].id = 42;
    assert(!snd_speech_match(&query, words, 2, 0, &id, &cost));
    words[1].count = 129;
    assert(snd_speech_match(&query, words, 2, 0, &id, &cost) < 0);
}

void features(snd_pack_t *pack) {
    speech();
    maps();
    spatial();
    buses(pack);
    units(pack);
    engines(pack);
    recording();
}

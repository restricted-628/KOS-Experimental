#include <assert.h>
#include <errno.h>
#include <string.h>
#include <dc/sound/mixer.h>
#include "cues.h"
#include "markers.h"

static ptrdiff_t read_at(void *p, uint64_t at, void *dst, size_t n) {
    if(at < 20 || at >= 24 || !n) return 0;
    *(uint8_t *)dst = ((const uint8_t *)p)[at - 20];
    return 1;
}

static void marker_lists(snd_pack_t *pack) {
    snd_mix_voice_t voice;
    snd_events_t queue = {0};
    snd_mixer_t mixer;
    snd_event_t e;
    int16_t samples[16];
    assert(!snd_mixer_init(&mixer, &voice, 1, 22050, 7, &queue));
    uint32_t key = snd_mixer_cue(&mixer, pack, SND_CUE_PING, 1);
    assert(key && !snd_mixer_markers(&mixer, key, snd_markers_PING, 4));
    assert(snd_mixer_markers(&mixer, key, NULL, 1) < 0);
    assert(snd_mixer_markers(&mixer, key, snd_markers_PING, 4097) < 0);
    assert(snd_mixer_markers(&mixer, key, (snd_marker_t[]){{2,0},{1,1}}, 2) < 0);
    assert(snd_mixer_markers(&mixer, key, (snd_marker_t[]){{3,0}}, 1) < 0);
    assert(!snd_mixer_loop(&mixer, key, 1, 3));
    assert(!snd_mixer_set(&mixer, key, &(snd_mix_settings_t){88200,255,128,0}, 0));
    /* A single output frame crosses 0,1,2,1. The following crosses 2,1,2,1. */
    assert(snd_mixer_render(&mixer, samples, NULL, 2) == 2);
    const unsigned ids[] = {0,1,2,3,1,2, 3,1,2,3,1,2};
    for(unsigned i = 0; i < sizeof(ids)/sizeof(*ids); ++i) {
        assert(snd_event_take(&queue, &e) == 1 && e.id == ids[i] && e.position == i/6);
        assert(e.source == SND_CUE_PING && e.session == 7 && e.generation == key);
    }
    assert(!queue.count && voice.wraps == 3 && voice.at == 2);
    assert(!snd_mixer_loop(&mixer, key, 0, 2));
    assert(!snd_mixer_set(&mixer, key, &(snd_mix_settings_t){11025,255,128,0}, 0));
    assert(snd_mixer_render(&mixer, samples, NULL, 1) == 1);
    assert(!snd_mixer_markers(&mixer, key, snd_markers_PING, 4));
    assert(snd_mixer_render(&mixer, samples, NULL, 4) == 4);
    assert(queue.count == 4 && !queue.dropped);
    assert(snd_event_take(&queue, &e) == 1 && e.id == 0 && e.position == 2);
    assert(snd_event_take(&queue, &e) == 1 && e.id == 1 && e.position == 4);
    assert(snd_event_take(&queue, &e) == 1 && e.id == 2 && e.position == 4);
    assert(snd_event_take(&queue, &e) == 1 && e.id == 0 && e.position == 6);
    assert(!snd_mixer_markers(&mixer, key, NULL, 0));
    assert(snd_mixer_render(&mixer, samples, NULL, 3) == 3 && !queue.count);

    snd_marker_t many[60] = {0};
    assert(!snd_mixer_markers(&mixer, key, many, 60));
    assert(snd_mixer_render(&mixer, samples, NULL, 1) == 1);
    assert(queue.count == SND_EVENTS_CAPACITY && queue.dropped == 60-SND_EVENTS_CAPACITY);
    queue.dropped = UINT32_MAX-1;
    assert(snd_mixer_render(&mixer, samples, NULL, 4) == 4 && queue.dropped == UINT32_MAX);
    assert(!snd_mixer_marker(&mixer, key, 0, 0) && !voice.markers);
    assert(!snd_mixer_markers(&mixer, key, many, 60));
    assert(snd_mixer_cue(&mixer, pack, SND_CUE_PING, 1) && !voice.markers);
    assert(snd_mixer_markers(&mixer, key, many, 60) < 0 && errno == ESTALE);
    snd_mixer_stop_all(&mixer);
    assert(!pack->borrows);
}

static int stereo_frame(void *user, uint32_t at, void *dst, size_t n) {
    static const uint8_t pcm[] = {0,128,255,127, 255,127,0,128};
    assert(n == 4 && (at == 0 || at == 4));
    if(at == 4 && !user) {
        errno = EIO;
        return -1;
    }
    memcpy(dst, pcm + at, n);
    return 0;
}

static void interpolation(void) {
    snd_mixer_t m;
    snd_mix_voice_t voice;
    int16_t out[12];
    uint8_t mono[] = {128, 132, 140, 255}, cache[4];
    snd_clip_t clip = {.data=mono, .frames=4, .hz=11025, .channels=1, .bits=8};
    assert(!snd_mixer_init(&m, &voice, 1, 22050, 1, NULL));
    uint32_t key = snd_mixer_play(&m, &clip, 0, 1, 255, 128);
    assert(key && !snd_mixer_loop(&m, key, 1, 3));
    assert(snd_mixer_render(&m, out, NULL, 6) == 6);
    const int16_t expected[] = {0, 512, 1024, 2048, 3072, 2048};
    for(unsigned i = 0; i < 6; ++i)
        assert(out[i * 2] == expected[i] && out[i * 2 + 1] == expected[i]);
    assert(voice.wraps == 1 && voice.at == 1);
    snd_mixer_stop_all(&m);

    clip = (snd_clip_t){.read=stereo_frame, .user=cache, .cache=cache, .cache_bytes=4,
                        .frames=2, .hz=11025, .channels=2, .bits=16};
    key = snd_mixer_play(&m, &clip, 0, 1, 255, 128);
    assert(key && !snd_mixer_loop(&m, key, 0, 2));
    assert(snd_mixer_render(&m, out, NULL, 4) == 4);
    assert(out[0] == -32768 && out[1] == 32767 && !out[2] && !out[3]);
    assert(out[4] == 32767 && out[5] == -32768 && !out[6] && !out[7]);
    assert(!snd_mixer_loop(&m, key, 0, 0));
    assert(snd_mixer_render(&m, out, NULL, 4) == 4);
    assert(out[6] == 32767 && out[7] == -32768 && !voice.active && !m.errors);

    clip.user = NULL;
    assert(snd_mixer_play(&m, &clip, 0, 1, 255, 128));
    assert(snd_mixer_render(&m, out, NULL, 2) == 2);
    assert(out[0] == -32768 && !out[2] && !out[3]);
    assert(!voice.active && voice.error == EIO && m.errors == 1);
}

void mixing(snd_pack_t *pack) {
    interpolation();
    marker_lists(pack);
    snd_mix_voice_t voices[2];
    snd_events_t events = {0};
    snd_mixer_t mixer;
    snd_mixer_t *m = &mixer;
    int16_t pcm[32], wet[32];
    snd_event_t event;
    assert(!snd_mixer_init(m, voices, 2, 22050, 11, &events));
    uint32_t a = snd_mixer_cue(m, pack, SND_CUE_PING, 3);
    assert(a && pack->borrows == 1);
    assert(!snd_mixer_loop(m, a, 1, 3));
    assert(snd_mixer_loop(m, a, 3, 3) < 0);
    assert(!snd_mixer_marker(m, a, 1, 90));
    assert(snd_mixer_render(m, pcm, NULL, 5)==5 && pcm[0]==100 && pcm[6]==200);
    assert(snd_event_take(&events,&event)==1 && event.position==1 && event.id==90);
    assert(snd_event_take(&events,&event)==1 && event.position==3 && event.generation==a);
    assert(!snd_mixer_loop(m, a, 0, 1));
    assert(!snd_mixer_pause_group(m,4,true));
    assert(snd_mixer_render(m,pcm,NULL,2)==2 && !pcm[0] && voices[0].rendered==5);
    assert(!snd_mixer_pause_group(m,4,false));
    uint32_t b = snd_mixer_cue(m, pack, SND_CUE_PING, 2);
    assert(b && pack->borrows==2);
    assert(!snd_mixer_cue(m,pack,SND_CUE_PING,1) && errno==EBUSY && pack->borrows==2);
    uint8_t bytes[]={129,127,255,0}, cache[2];
    snd_slice_t src={read_at,bytes,20,4};
    snd_clip_t clip={.read=snd_slice_read,.user=&src,.cache=cache,.cache_bytes=2,
                     .frames=2,.channels=2,.bits=8,.hz=22050};
    uint32_t c=snd_mixer_play(m,&clip,9,2,255,128);
    assert(c && !snd_mixer_status(m,b) && pack->borrows==1 && m->stolen==1);
    assert(!snd_mixer_set(m,c,&(snd_mix_settings_t){22050,255,128,255},0));
    assert(snd_mixer_render(m,pcm,wet,2)==2);
    assert(pcm[0]==356 && pcm[1]==-156 && wet[0]==256 && wet[1]==-256);
    assert(!snd_mixer_status(m,c)->active && snd_mixer_status(m,c)->rendered==2);
    assert(!snd_mixer_stop_group(m,4,2));
    assert(snd_mixer_render(m,pcm,NULL,3)==3 && pcm[0]==100 && pcm[2]==50 && !pcm[4]);
    assert(!pack->borrows);
    a=snd_mixer_cue(m,pack,SND_CUE_PING,1);
    src.bytes=0;
    b=snd_mixer_play(m,&clip,9,2,255,128);
    assert(snd_mixer_render(m,pcm,NULL,3)==3 && pcm[4]==300);
    assert(a && b && m->errors==1 && snd_mixer_status(m,b)->error==EINVAL);
    assert(!pack->borrows);
    a=snd_mixer_cue(m,pack,SND_CUE_PING,1);
    assert(!snd_mixer_group(m,4,&(snd_mix_settings_t){11025,255,128,0},0));
    assert(!snd_mixer_marker(m,a,0,42));
    uint64_t base=m->rendered;
    assert(snd_mixer_render(m,pcm,NULL,6)==6);
    assert(snd_event_take(&events,&event)==1 && event.position==base && !events.count);
    assert(!pack->borrows);
    const snd_control_point_t table[]={{.hz=10000,.pan=128,.cutoff=8100},
                                       {.hz=30000,.key=100,.pan=128,.cutoff=8100}};
    snd_control_point_t point;
    snd_engine_bias_t bias={12,0,-200,200,20};
    assert(!snd_engine_eval(table,2,50,&bias,&point));
    assert(point.hz==40000 && !point.pan && point.cutoff==8191 && point.send==15);
    bias.semitones=-12;
    assert(!snd_engine_eval(table,2,50,&bias,&point) && point.hz==10000);
    snd_mixer_stop_all(m);
}

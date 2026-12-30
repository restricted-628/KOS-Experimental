/* Mix a short menu click into a stereo stream. No files or sound pack. */
#include <kos.h>
#include <dc/sound/mixer.h>
#include <dc/sound/stream.h>
#include <kos/multiplayer.h>

KOS_INIT_FLAGS(INIT_DEFAULT);

enum { RATE = 22050, CHANNEL_BYTES = 4096 };
static snd_mixer_t mixer;
static snd_mix_voice_t voices[4];
static _Alignas(32) int16_t stereo[CHANNEL_BYTES];
static int16_t click[512];

static void *refill(snd_stream_hnd_t stream, int bytes, int *received) {
    (void)stream;
    *received = 0;
    /* Two PCM16 channels: the callback requests bytes, the mixer frames. */
    if(bytes > 0 && (size_t)bytes <= sizeof(stereo) && bytes % 4 == 0) {
        int frames = snd_mixer_render(&mixer, stereo, NULL, bytes / 4);
        if(frames > 0)
            *received = frames * 4;
    }
    return stereo;
}

static int menu(snd_stream_hnd_t stream) {
    mp_session_t input;
    const snd_clip_t cue = {
        .data = click, .frames = 512, .hz = RATE, .channels = 1, .bits = 16
    };
    if(mp_init(&input, 1) || mp_join(&input, MP_LOCAL, 0) < 0)
        return 1;
    puts("Press A for a click, START to exit (port A)");
    for(;;) {
        mp_poll(&input);
        unsigned pressed = input.frame.players[0].pressed;
        if(pressed & CONT_START)
            return 0;
        if((pressed & CONT_A) && !snd_mixer_play(&mixer, &cue, 0, 1, 160, 128))
            return 1;
        if(snd_stream_poll_ex(stream) < 0)
            return 1;
        vid_waitvbl();
    }
}

int main(void) {
    /* A short, decaying pulse. Replace with your own resident mono PCM16. */
    for(int i = 0; i < 512; ++i)
        click[i] = (512 - i) * ((i & 16) ? -12 : 12);

    snd_stream_config_t cfg;
    if(snd_mixer_init(&mixer, voices, 4, RATE, 1, NULL) ||
       snd_stream_config_init(&cfg) || snd_stream_init_ex(2, CHANNEL_BYTES))
        return 1;
    cfg.sample_rate = RATE;
    cfg.channels = 2;
    cfg.channel[0].pan = 0;
    cfg.channel[1].pan = 255;

    int result = 1;
    snd_stream_hnd_t stream = snd_stream_alloc(refill, CHANNEL_BYTES);
    if(stream != SND_STREAM_INVALID) {
        if(!snd_stream_start_ex(stream, &cfg))
            result = menu(stream);
        /* A failed drain leaves the stream and its buffers owned. */
        while(snd_stream_destroy_ex(stream, 1000)) {
            perror("Waiting for stream to drain");
            thd_sleep(100);
        }
    }
    snd_stream_shutdown();
    snd_mixer_stop_all(&mixer);
    snd_shutdown();
    return result;
}

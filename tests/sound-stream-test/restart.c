/* Run as a standalone Dreamcast program with the PCM16 restart provider.
   No media files or audible samples are required. */
#include <kos.h>
#include "snd_pcm16_restart.h"

KOS_INIT_FLAGS(INIT_DEFAULT & ~INIT_MMU);

#define CHECK(expr) do { if(!(expr)) { \
    printf("RESTART FAIL line=%d errno=%d: %s\n", __LINE__, errno, #expr); \
    return 1; \
} } while(0)

static int silence(void *context, int16_t *output, uint32_t frames) {
    (void)context;
    (void)output;
    (void)frames;
    return 0; /* The stream fills the short read with zeroes. */
}

int main(void) {
    CHECK(snd_stream_init_ex(2, 40960) == 0);
    snd_port_t port;
    CHECK(snd_port_reserve(1, &port) == 0);
    CHECK(snd_port_playback_attach(port) == 0);
    snd_channel_config_t c;
    CHECK(snd_channel_config_init(&c) == 0);
    c.sample_address = snd_mem_malloc(8192);
    CHECK(c.sample_address);
    spu_memset(c.sample_address, 0, 8192);
    c.sample_count = c.loop_end = 4096;
    c.sample_rate = 22050;
    c.loop_enabled = true;
    for(int i = 0; i < 12; ++i) {
        snd_port_operation_t op;
        snd_channel_observation_t obs;
        snd_port_playback_state_t old, next;
        c.format = i % 2 ? SND_CHANNEL_SAMPLE_ADPCM : SND_CHANNEL_SAMPLE_PCM16;
        CHECK(snd_port_playback_start(port, &c, 0, &op) == 1);
        CHECK(snd_port_playback_poll(&op, 100, &obs) == 0);
        CHECK(snd_port_playback_consume(&op, 100) == 0);
        CHECK(snd_port_playback_get_state(port, 100, &old) == 0);
        CHECK(snd_pcm16_park_port(&old, 100, &next) < 0 && errno == EINVAL);
        CHECK(snd_port_playback_stop(port, &op) == 0);
        CHECK(snd_port_playback_poll(&op, 100, &obs) == 0);
        CHECK(snd_port_playback_consume(&op, 100) == 0);
        CHECK(snd_port_playback_get_state(port, 100, &old) == 0);
        CHECK(snd_pcm16_park_port(&old, 100, &next) == 0);
        CHECK(next.start_token > old.command_token && !next.key_on);
        CHECK(next.state == SND_PLAYBACK_STOPPED && next.channel == old.channel);
        CHECK(snd_pcm16_park_port(&old, 100, &next) < 0 && errno == ESTALE);
    }
    for(unsigned n = 1; n <= 2; ++n) {
        snd_stream_config_t s;
        CHECK(snd_stream_config_init(&s) == 0);
        s.channels = n;
        s.sample_rate = 24000;
        snd_ordinary_pcm16_t *pcm;
        CHECK(snd_ordinary_pcm16_open(&pcm, &s, 16384, silence, NULL) == 0);
        CHECK(snd_ordinary_pcm16_start(pcm) == 0);
        for(int i = 0; i < 12; ++i) {
            thd_sleep(12);
            CHECK(snd_ordinary_pcm16_poll(pcm) == 0);
            CHECK(snd_ordinary_pcm16_stop(pcm, 400) == 0);
            bool attempted = false;
            s.sample_rate = i % 2 ? 24000 : 22050;
            CHECK(snd_ordinary_pcm16_restart(pcm, &s, silence, NULL, 400, &attempted) == 0);
            CHECK(attempted);
        }
        CHECK(snd_ordinary_pcm16_stop(pcm, 400) == 0);
    }
    puts("PCM16 RESTART PASS");
    return 0;
}

/* KallistiOS ##version##
   Learn two isolated commands from a Maple microphone. */
#include <kos.h>
#include <dc/maple/sip.h>
#include <dc/sound/record.h>
#include <stdio.h>

#define SAMPLES (128 * 96)
static uint8_t ring[8192], codes[SAMPLES];
static int16_t pcm[SAMPLES];
static snd_speech_template_t words[3];

static int capture_take(sip_capture_t *capture, unsigned take) {
    static const char *prompts[] = {"first word", "second word", "either word"};
    if(!capture) {
        /* Compressor and timing smoke test for systems without a microphone. */
        unsigned period = take == 1 ? 16 : 8;
        for(unsigned i = 0; i < SAMPLES; ++i)
            pcm[i] = i % period < period / 2 ? 8000 : -8000;
    }
    else {
        printf("Get ready for the %s\n", prompts[take]);
        thd_sleep(1500);
        sip_stream_t *stream = sip_stream_open(capture, true);
        if(!stream) return -1;
        puts("Speak now");
        uint64_t deadline = timer_ms_gettime64() + 3000;
        unsigned used = 0;
        while(used < SAMPLES && timer_ms_gettime64() < deadline) {
            unsigned left = SAMPLES - used;
            ssize_t n = sip_stream_read(stream, pcm + used, left < 256 ? left : 256);
            if(n < 0) break;
            used += n;
            thd_sleep(5);
        }
        sip_stream_status_t info;
        bool valid = !sip_stream_get_status(stream, &info) &&
                     !info.disconnected && !info.overrun && used == SAMPLES;
        if(sip_stream_close(stream) || !valid) return -1;
    }
    if(snd_ulaw_encode(codes, pcm, SAMPLES) || snd_ulaw_decode(pcm, codes, SAMPLES))
        return -1;
    return snd_speech_analyze(&words[take], take + 1, pcm, SAMPLES, 8000, 700);
}

int main(void) {
    maple_device_t *mic = maple_enum_type(0, MAPLE_FUNC_MICROPHONE);
    sip_capture_t *capture = NULL;
    int result = 1;
    if(mic) {
        if(sip_set_sample_type(mic, SIP_SAMPLE_16BIT_SIGNED) != MAPLE_EOK ||
           sip_set_frequency(mic, SIP_SAMPLE_8KHZ) != MAPLE_EOK ||
           sip_set_gain(mic, SIP_DEFAULT_GAIN) != MAPLE_EOK) return 1;
        capture = sip_capture_create(mic, ring, sizeof(ring));
        if(!capture) return 1;
        if(sip_capture_start(capture, true) != MAPLE_EOK) goto finish;
    }
    else puts("No SIP attached. Testing generated tones only.");

    for(unsigned i = 0; i < 3; ++i) {
        if(capture_take(capture, i)) {
            puts("Incomplete take, overrun, disconnect or insufficient signal.");
            goto finish;
        }
    }
    unsigned cost;
    uint32_t id;
    int matched = snd_speech_match(words + 2, words, 2, 320, &id, &cost);
    if(matched < 0) goto finish;
    if(!mic) {
        if(!matched || id != 1 || cost) goto finish;
        puts("VOICE TEMPLATE PASS generated tones and mu-law round trip");
    }
    else if(matched) printf("Closest command %lu, cost %u\n", (unsigned long)id, cost);
    else printf("No clear match, cost %u\n", cost);
    result = 0;
finish:
    if(capture) {
        if(sip_capture_stop(capture, true) != MAPLE_EOK) result = 1;
        if(sip_capture_destroy(capture)) {
            puts("Capture still owns the ring. Retaining storage.");
            for(;;) thd_sleep(1000);
        }
    }
    return result;
}

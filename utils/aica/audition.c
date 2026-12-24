/* Host audition of the subset used by the native effects constructors.
   stdin is one DSPP image followed by pairs of little-endian PCM16 inputs. */
#include <stdio.h>
#include <stdlib.h>
#include <dc/sound/pack.h>
#include "dsp_model.h"

static model_t model;

static int output(int value, unsigned *clipped) {
    if(value > 32767 || value < -32768) {
        ++*clipped;
        value = value < 0 ? -32768 : 32767;
    }
    return putchar(value & 255) == EOF || putchar((value >> 8) & 255) == EOF;
}

int main(int argc, char **argv) {
    uint8_t image[1448], data[4];
    snd_pack_t owner = {0};
    snd_asset_t asset = {.owner=&owner, .type=SND_ASSET_DSP, .data=image, .bytes=sizeof(image)};
    snd_dsp_program_t program;
    snd_dsp_output_t mix[16];
    int32_t inputs[50] = {0};
    unsigned clipped = 0;
    if(argc != 3 || fread(image, 1, sizeof(image), stdin) != sizeof(image) ||
       snd_pack_dsp(&asset, &program, mix) < 0) return 1;
    int first = atoi(argv[1]), second = atoi(argv[2]);
    if(first < 32 || second < 32 || first >= 50 || second >= 50 || first == second)
        return 1;

    size_t n;
    while((n = fread(data, 1, sizeof(data), stdin)) != 0) {
        if(n != sizeof(data)) return 1;
        inputs[first] = (int16_t)(data[0] | data[1] << 8) * 256;
        inputs[second] = (int16_t)(data[2] | data[3] << 8) * 256;
        if(sample(&model, &program, inputs)) return 2;
        /* Linear monitor levels, independent of the hardware attenuation law. */
        int l = 0, r = 0;
        for(unsigned i = 0; i < 16; ++i) {
            int wet = model.output[i] * mix[i].level / 15;
            unsigned pan = mix[i].pan;
            l += pan <= 128 ? wet : wet * (255 - (int)pan) / 127;
            r += pan >= 128 ? wet : wet * (int)pan / 128;
        }
        if(output(l, &clipped) || output(r, &clipped)) return 1;
    }
    if(ferror(stdin) || fflush(stdout)) return 1;
    fprintf(stderr, "%u\n", clipped);
    return 0;
}

/* Emit source-level native images. Never serialize host pointers or struct padding. */
#include <stdio.h>
#include <stdlib.h>
#include "dsp_effects.h"

static unsigned current;

static void check(int rc) {
    if(rc) {
        fprintf(stderr, "invalid fields or layout in program %u\n", current);
        exit(1);
    }
}

static void words(const uint16_t *values, unsigned count) {
    for(unsigned i = 0; i < count; ++i)
        printf("%u%s", (unsigned)values[i], i + 1 == count ? "" : ",");
}

static void save_words(FILE *file, const uint16_t *values, unsigned count) {
    for(unsigned i = 0; i < count; ++i) {
        fputc(values[i] & 255, file);
        fputc(values[i] >> 8, file);
    }
}

static void emit(const snd_dsp_program_t *p, const snd_dsp_output_t *mix) {
    size_t bytes;
    check(snd_dsp_program_validate(p, &bytes));
    char filename[32];
    snprintf(filename, sizeof(filename), "program-%u.dsp", current);
    FILE *file = fopen(filename, "wb");
    if(!file)
        exit(1);
    fwrite("DSPP", 1, 4, file);
    fputc(current, file);
    fputc(p->ring_size, file);
    fputc(0, file);
    fputc(0, file);
    save_words(file, p->coefficients, SND_DSP_COEFFICIENT_COUNT);
    save_words(file, p->addresses, SND_DSP_ADDRESS_COUNT);
    for(unsigned i = 0; i < SND_DSP_STEP_COUNT; ++i)
        save_words(file, p->steps[i].word, SND_DSP_STEP_WORDS);
    for(unsigned i = 0; i < SND_DSP_OUTPUT_COUNT; ++i) {
        fputc(mix[i].level, file);
        fputc(mix[i].pan, file);
    }
    if(ferror(file) || fclose(file))
        exit(1);
    fprintf(stderr, "%zu %u\n", bytes, (unsigned)snd_dsp_program_uses_ram(p));
    printf("static const snd_dsp_program_t aica_program_%u = {\n    {", current);
    words(p->coefficients, SND_DSP_COEFFICIENT_COUNT);
    printf("},\n    {");
    words(p->addresses, SND_DSP_ADDRESS_COUNT);
    puts("},\n    {");
    for(unsigned i = 0; i < SND_DSP_STEP_COUNT; ++i) {
        printf("        {{");
        words(p->steps[i].word, SND_DSP_STEP_WORDS);
        puts("}},");
    }
    printf("    }, (snd_dsp_ring_size_t)%u, NULL, 0\n};\n", (unsigned)p->ring_size);
    printf("static const snd_dsp_output_t aica_mix_%u[] = {\n", current);
    for(unsigned i = 0; i < SND_DSP_OUTPUT_COUNT; ++i)
        printf("    {%u,%u},\n", (unsigned)mix[i].level, (unsigned)mix[i].pan);
    puts("};");
}

int main(void) {
    puts("#pragma once\n#include <dc/sound/dsp.h>");
#include "patches.inc"
    return fflush(stdout) != 0;
}

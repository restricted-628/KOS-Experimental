/* KallistiOS ##version##
   Run the SDK readers on the completed project before publishing it. */
#include <dc/sound/pack.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

int main(void) {
    struct stat st;
    snd_pack_t pack = {0};
    if(fstat(STDIN_FILENO, &st) || st.st_size < 32 || st.st_size > UINT32_MAX)
        return 1;
    size_t bytes = (size_t)st.st_size;
    const uint8_t *image = mmap(NULL, bytes, PROT_READ, MAP_PRIVATE, STDIN_FILENO, 0);
    if(image == MAP_FAILED || snd_pack_mount(&pack, image, bytes))
        return 1;

    for(uint32_t i = 1; i <= pack.count; ++i) {
        const uint8_t *row = image + 32 * i;
        uint32_t cue = row[0] | (uint32_t)row[1] << 8 |
                       (uint32_t)row[2] << 16 | (uint32_t)row[3] << 24;
        snd_asset_t asset = {0};
        if(snd_pack_get(&pack, cue, &asset))
            return 1;
        if(asset.type == SND_ASSET_DSP) {
            snd_dsp_program_t program;
            snd_dsp_output_t outputs[SND_DSP_OUTPUT_COUNT];
            if(snd_pack_dsp(&asset, &program, outputs) < 0) {
                fprintf(stderr, "Invalid DSP preset in cue %u\n", cue);
                return 1;
            }
        }
        if(snd_pack_release(&asset))
            return 1;
    }
    return snd_pack_unmount(&pack) || munmap((void *)image, bytes);
}

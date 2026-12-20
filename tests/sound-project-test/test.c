#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <dc/sound/stems.h>
#include "cues.h"
#include "markers.h"
#include "programs.h"
#include "abk.h"
#include "asq.h"

void controls(void);
void mixing(snd_pack_t *pack);
static int reject;
int fail_join;

static int fetch(void *user, uint32_t off, void *dst, size_t bytes) {
    if(reject)
        return -1;
    memcpy(dst, (uint8_t *)user + off, bytes);
    return 0;
}

int main(int argc, char **argv) {
    uint8_t data[16384], stage[16384], scratch[4];
    snd_pack_t pack = {0};
    snd_pack_load_t job = {0};
    snd_asset_t asset = {0};
    assert(argc == 2);
    FILE *f = fopen(argv[1], "rb");
    assert(f);
    size_t n = fread(data, 1, sizeof(data), f);
    assert(feof(f));
    fclose(f);
    assert(!snd_pack_mount(&pack, data, n));
    assert(snd_pack_get(&pack, 4, &asset) < 0 && errno == ENOENT);
    assert(snd_markers_SONG[0].position == 32 && snd_markers_SONG[0].id == 0);
    assert(!snd_pack_select(&pack, SND_ASSET_DSP, 0, 0, 8, &asset));
    assert(asset.id == SND_CUE_FX2 && !snd_pack_release(&asset));
    assert(!snd_pack_get(&pack, SND_CUE_SONG, &asset));
    asq_bank_t bank;
    aica_seq_event_t events[8];
    assert(!asq_begin(&bank, asset.data, asset.bytes, events, 8));
    int ready;
    do {
        ready = asq_step(&bank);
    } while(!ready);
    assert(ready == 1 && bank.layout.events == 5 && events[4].delta == 16);
    assert(events[0].kind == AICA_SEQ_TEMPO && events[1].status == 0xc0);
    assert(events[2].status == 0x90 && events[3].b == 0 && events[3].delta == 16);
    assert(!snd_pack_release(&asset));
    assert(!snd_pack_get(&pack, SND_CUE_KIT, &asset) && asset.type == SND_ASSET_ABK);
    abk_plan_t plan;
    abk_sample_t sample;
    abk_zone_t zone;
    assert(abk_plan_build(asset.data, asset.bytes, &plan, &sample, 1, &zone, 1) == ABK_OK);
    assert(sample.loop_end == 64 && zone.values[1] == 2 && zone.values[8] == -1);
    assert(snd_pack_unmount(&pack) < 0 && errno == EBUSY);
    assert(!snd_pack_begin(&job, stage, n, n, fetch, data));
    assert(snd_pack_step(&job, &pack, 0) < 0);
    reject = 1;
    assert(snd_pack_step(&job, &pack, 10) < 0 && job.offset == 0);
    reject = 0;
    assert(!snd_pack_step(&job, &pack, 10) && job.offset == 10);
    snd_pack_cancel(&job);
    assert(!job.read && pack.image == data);
    assert(!snd_pack_begin(&job, stage, n, n, fetch, data));
    assert(snd_pack_step(&job, &pack, n) < 0 && errno == EBUSY && pack.image == data);
    assert(!snd_pack_release(&asset) && snd_pack_release(&asset) < 0);
    assert(snd_pack_step(&job, &pack, n) == 1 && pack.image == stage);
    snd_loader_t *loader = NULL;
    assert(snd_loader_start(&loader, &pack, stage+1, n, n, fetch, stage, 256) < 0 && errno == EBUSY);
    assert(!snd_loader_start(&loader, &pack, data, n, n, fetch, stage, 17));
    fail_join = 1;
    assert(snd_loader_cancel(&loader) < 0 && loader && pack.image == stage);
    fail_join = 0;
    assert(!snd_loader_cancel(&loader) && !loader && pack.image == stage);
    reject = 1;
    assert(!snd_loader_start(&loader, &pack, data, n, n, fetch, stage, 256));
    while(!(ready = snd_loader_poll(&loader))) {}
    assert(ready < 0 && errno == EIO && !loader && pack.image == stage);
    reject = 0;
    assert(!snd_pack_get(&pack, SND_CUE_SONG, &asset));
    assert(!snd_loader_start(&loader, &pack, data, n, n, fetch, stage, 17));
    while(!(ready = snd_loader_poll(&loader))) {}
    assert(ready < 0 && errno == EBUSY && loader && pack.image == stage);
    assert(!snd_pack_release(&asset));
    assert(snd_loader_poll(&loader) == 1 && !loader && pack.image == data);
    assert(!snd_pack_mount(&pack, stage, n));
    data[32] = 0;
    assert(snd_pack_mount(&pack, data, n) < 0 && pack.image == stage);
    assert(aica_spatial_5[0].position_coefficients[0] == 2048 * 8);
    assert(aica_spatial_5[3].position_coefficients[127 * 3 + 2] == 2048 * 8);
    for(int i = 0; i < 6; ++i) {
        snd_dsp_program_t program;
        snd_dsp_output_t outputs[SND_DSP_OUTPUT_COUNT];
        assert(!snd_pack_get(&pack, SND_CUE_FX0 + i, &asset));
        assert(snd_pack_dsp(&asset, &program, outputs) == i);
        assert(snd_dsp_program_uses_ram(&program) == (i == 1 || i == 2));
        if(i == 5) {
            assert(!memcmp(program.coefficients, aica_program_5.coefficients, sizeof(program.coefficients)));
            assert(!memcmp(outputs, aica_mix_5, sizeof(outputs)));
        }
        assert(!snd_pack_release(&asset));
    }
    assert(!snd_pack_get(&pack, SND_CUE_MIX, &asset) && asset.group == 3);
    snd_stems_t s;
    int16_t out[12];
    assert(snd_stems_open(&s, fetch, (void *)asset.data, asset.bytes, scratch, 3) < 0);
    assert(!snd_stems_open(&s, fetch, (void *)asset.data, asset.bytes, scratch, 4));
    assert(!snd_stems_marker(&s, 1));
    assert(snd_stems_render(&s, out, 6) == 3 && s.hits == 1);
    assert(out[0] == 150 && out[1] == 150 && out[2] == 32767 && out[4] == 300);
    assert(!snd_stems_mix(&s, 2, 0, 128, 0));
    assert(!snd_stems_mix(&s, 1, 0, 128, 2));
    s.loop = true;
    assert(snd_stems_render(&s, out, 6) == 6 && s.wraps == 2 && s.hits == 3);
    assert(out[0] == 100 && out[2] == 100 && !out[4] && !out[11]);
    assert(!snd_stems_mix(&s, 1, 255, 128, 3));
    assert(snd_stems_render(&s, out, 3) == 3 && s.mix[0].gain[0] == 8388608);
    assert(!snd_stems_mix(&s, 1, 0, 128, 16777216));
    assert(snd_stems_render(&s, out, 2) == 2 && s.mix[0].gain[0] == 8388607);
    assert(!snd_stems_seek(&s, 2));
    s.paused = true;
    assert(!snd_stems_render(&s, out, 1));
    s.paused = false;
    reject = 1;
    assert(snd_stems_render(&s, out, 1) < 0 && s.position == 2);
    assert(!snd_pack_release(&asset));
    mixing(&pack);
    assert(!snd_pack_unmount(&pack));
    controls();
    puts("sound project tests passed");
    return 0;
}

/* KallistiOS ##version## */
#include <dc/sound/pack.h>
#include <errno.h>
#include <string.h>

static uint32_t word(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int fail(int error) {
    errno = error;
    return -1;
}

int snd_pack_mount(snd_pack_t *pack, const void *image, size_t bytes) {
    const uint8_t *p = image;
    if(!pack || !p || bytes < 32 || memcmp(p, "KOSPACK1", 8) || word(p + 12) != bytes)
        return fail(EINVAL);
    if(pack->borrows)
        return fail(EBUSY);

    uint32_t count = word(p + 8);
    if(!count || count > 1024 || 32 * (count + 1) > bytes)
        return fail(EINVAL);
    uint32_t next = 32 * (count + 1), last = 0;

    for(uint32_t i = 1; i <= count; ++i) {
        const uint8_t *item = p + i * 32;
        uint32_t type = word(item + 4), length = word(item + 12);
        if(word(item) <= last || type < SND_ASSET_DATA || type > SND_ASSET_DSP ||
           word(item + 8) != next || !length || length > bytes - next ||
           next + length > UINT32_MAX - 31)
            return fail(EINVAL);
        next = (next + length + 31) & ~31u;
        if(next > bytes)
            return fail(EINVAL);
        last = word(item);
    }
    if(next != bytes)
        return fail(EINVAL);
    *pack = (snd_pack_t){p, next, count, 0};
    return 0;
}

int snd_pack_unmount(snd_pack_t *pack) {
    if(!pack)
        return fail(EINVAL);
    if(pack->borrows)
        return fail(EBUSY);
    memset(pack, 0, sizeof(*pack));
    return 0;
}

int snd_pack_get(snd_pack_t *pack, uint32_t id, snd_asset_t *asset) {
    if(!pack || !pack->image || !id || !asset || asset->owner)
        return fail(EINVAL);
    if(pack->borrows == UINT32_MAX)
        return fail(EOVERFLOW);
    uint32_t low = 1, high = pack->count;
    while(low <= high) {
        uint32_t mid = (low + high) / 2;
        const uint8_t *item = pack->image + mid * 32;
        if(id < word(item))
            high = mid - 1;
        else if(id > word(item))
            low = mid + 1;
        else {
            *asset = (snd_asset_t){pack, pack->image + word(item + 8), word(item + 12),
                                  id, (snd_asset_type_t)word(item + 4),
                                  item[16], item[17], item[18], item[19]};
            ++pack->borrows;
            return 0;
        }
    }
    return fail(ENOENT);
}

int snd_pack_select(snd_pack_t *pack, snd_asset_type_t type, uint8_t group,
                    uint8_t variation, uint32_t choice, snd_asset_t *asset) {
    if(!pack || !pack->image || !asset || asset->owner ||
       type < SND_ASSET_DATA || type > SND_ASSET_DSP)
        return fail(EINVAL);
    uint32_t matches = 0;
    for(unsigned pass = 0; pass < 2; ++pass) {
        for(uint32_t i = 1; i <= pack->count; ++i) {
            const uint8_t *item = pack->image + i * 32;
            if(word(item + 4) != (uint32_t)type || item[18] != group || item[19] != variation)
                continue;
            if(pass == 0)
                ++matches;
            else if(choice-- == 0)
                return snd_pack_get(pack, word(item), asset);
        }
        if(!matches)
            break;
        choice %= matches;
    }
    return fail(ENOENT);
}

int snd_pack_release(snd_asset_t *asset) {
    if(!asset || !asset->owner || !asset->owner->borrows)
        return fail(EINVAL);
    --asset->owner->borrows;
    memset(asset, 0, sizeof(*asset));
    return 0;
}

int snd_pack_begin(snd_pack_load_t *job, void *buffer, size_t capacity,
                   uint32_t bytes, snd_asset_reader_t read, void *user) {
    if(!job || !buffer || !read || bytes < 64 || bytes > capacity)
        return fail(EINVAL);
    if(job->read)
        return fail(EBUSY);
    *job = (snd_pack_load_t){buffer, read, user, bytes, 0};
    return 0;
}

int snd_pack_step(snd_pack_load_t *job, snd_pack_t *pack, size_t budget) {
    if(!job || !job->read || !pack || !budget)
        return fail(EINVAL);
    uintptr_t a = (uintptr_t)job->buffer, b = (uintptr_t)pack->image;
    if(pack->image && (a < b ? b - a < job->size : a - b < pack->size))
        return fail(EBUSY);
    size_t n = job->size - job->offset;
    if(n > budget)
        n = budget;
    if(n && job->read(job->user, job->offset, job->buffer + job->offset, n))
        return -1;
    job->offset += (uint32_t)n;
    if(job->offset < job->size)
        return 0;
    if(snd_pack_mount(pack, job->buffer, job->size))
        return -1;
    snd_pack_cancel(job);
    return 1;
}

void snd_pack_cancel(snd_pack_load_t *job) {
    if(job)
        memset(job, 0, sizeof(*job));
}

static uint16_t half(const uint8_t **p) {
    uint16_t value = (uint16_t)((*p)[0] | (*p)[1] << 8);
    *p += 2;
    return value;
}

int snd_pack_dsp(const snd_asset_t *asset, snd_dsp_program_t *program,
                 snd_dsp_output_t outputs[SND_DSP_OUTPUT_COUNT]) {
    if(!asset || !asset->owner || !program || !outputs ||
       asset->type != SND_ASSET_DSP || asset->bytes != 1448)
        return fail(EINVAL);
    const uint8_t *p = asset->data;
    if(memcmp(p, "DSP1", 4) || p[4] > 127 || p[5] > 3 || p[6] || p[7])
        return fail(EINVAL);
    snd_dsp_program_init(program);
    program->ring_size = (snd_dsp_ring_size_t)p[5];
    p += 8;
    for(unsigned i = 0; i < SND_DSP_COEFFICIENT_COUNT; ++i)
        program->coefficients[i] = half(&p);
    for(unsigned i = 0; i < SND_DSP_ADDRESS_COUNT; ++i)
        program->addresses[i] = half(&p);
    for(unsigned i = 0; i < SND_DSP_STEP_COUNT; ++i)
        for(unsigned j = 0; j < SND_DSP_STEP_WORDS; ++j)
            program->steps[i].word[j] = half(&p);
    for(unsigned i = 0; i < SND_DSP_OUTPUT_COUNT; ++i, p += 2) {
        if(p[0] > 15)
            return fail(EINVAL);
        outputs[i] = (snd_dsp_output_t){p[0], p[1]};
    }
    if(snd_dsp_program_validate(program, NULL))
        return -1;
    return asset->data[4];
}

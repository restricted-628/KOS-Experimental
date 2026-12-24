/* KallistiOS ##version## */
#include <dc/sound/pack.h>
#include <kos/asset_checks.h>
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

static int mount_image(snd_pack_t *pack, const void *image, size_t bytes, bool project) {
    const uint8_t *p = image;
    if(!pack || !p || bytes < 32 || memcmp(p, "KOSPACKS", 8) || word(p + 12) != bytes)
        return fail(EINVAL);
    if(pack->borrows)
        return fail(EBUSY);

    uint32_t count = word(p + 8);
    if(!count || count > 1024 || 32 * (count + 1) > bytes)
        return fail(EINVAL);
    if(project && !KOS_ASSET_CHECKS) {
        *pack = (snd_pack_t){p, (uint32_t)bytes, count, 0, true};
        return 0;
    }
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
    *pack = (snd_pack_t){p, next, count, 0, project};
    return 0;
}

int snd_pack_mount(snd_pack_t *pack, const void *image, size_t bytes) {
    return mount_image(pack, image, bytes, false);
}

int snd_pack_mount_project(snd_pack_t *pack, const void *image, size_t bytes) {
    return mount_image(pack, image, bytes, true);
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
            uint32_t pos = word(item + 8), length = word(item + 12);
            if(pos > pack->size || length > pack->size - pos)
                return fail(EINVAL);
            *asset = (snd_asset_t){pack, pack->image + pos, length,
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

int snd_pack_get_set(snd_pack_t *pack, const snd_pack_request_t *requests,
                     snd_asset_t *assets, size_t count) {
    if(!requests || !assets || !count) return fail(EINVAL);
    for(size_t i = 0; i < count; ++i) {
        if(snd_pack_get(pack, requests[i].id, assets + i)) {
            while(i) snd_pack_release(assets + --i);
            return -1;
        }
        if(assets[i].type != requests[i].type) {
            snd_pack_release_set(pack, assets, i + 1);
            return fail(EINVAL);
        }
    }
    return 0;
}

int snd_pack_release_set(snd_pack_t *pack, snd_asset_t *assets, size_t count) {
    if(!pack || !assets || !count || count > pack->borrows) return fail(EINVAL);
    for(size_t i = 0; i < count; ++i)
        if(assets[i].owner != pack) return fail(EINVAL);
    for(size_t i = 0; i < count; ++i)
        snd_pack_release(assets + i);
    return 0;
}

int snd_pack_begin(snd_pack_load_t *job, void *buffer, size_t capacity,
                   uint32_t bytes, snd_asset_reader_t read, void *user) {
    if(!job || !buffer || !read || bytes < 64 || bytes > capacity)
        return fail(EINVAL);
    if(job->read)
        return fail(EBUSY);
    *job = (snd_pack_load_t){buffer, read, user, bytes, 0, false};
    return 0;
}

int snd_pack_begin_project(snd_pack_load_t *job, void *buffer, size_t capacity,
                           uint32_t bytes, snd_asset_reader_t read, void *user) {
    if(snd_pack_begin(job, buffer, capacity, bytes, read, user))
        return -1;
    job->project = true;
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
    if(mount_image(pack, job->buffer, job->size, job->project))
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
    bool check = KOS_ASSET_CHECKS || !asset->owner->project;
    if(check && (memcmp(p, "DSPP", 4) || p[4] > 127 || p[5] > 3 || p[6] || p[7]))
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
        if(check && p[0] > 15)
            return fail(EINVAL);
        outputs[i] = (snd_dsp_output_t){p[0], p[1]};
    }
    if(check && snd_dsp_program_validate(program, NULL))
        return -1;
    return asset->data[4];
}

int snd_multiunit_open(snd_multiunit_t *unit, const void *image, size_t bytes) {
    const uint8_t *p = image;
    if(!unit || !p || bytes < 32 || memcmp(p, "SMLT", 4)) return fail(EINVAL);
    uint32_t version = word(p + 4), count = word(p + 8);
    size_t cursor = 32 * (count + 1);
    if((version != 2 && version != 0x101) || !count || count > 1024 || cursor > bytes)
        return fail(EINVAL);
    for(unsigned i = 0; i < count; ++i) {
        const uint8_t *row = p + 32 * (i + 1);
        static const char tags[][5] = {
            "SMPB", "SMDB", "SMSB", "SOSB", "SFPB", "SFOB", "SFPW", "SPSR"
        };
        unsigned j = 0;
        while(j < sizeof(tags) / sizeof(tags[0]) && memcmp(row, tags[j], 4)) ++j;
        if(j == sizeof(tags) / sizeof(tags[0])) return fail(EINVAL);
        uint32_t addr = word(row + 8), size = word(row + 12);
        if(((addr | size) & 31) || addr > 0x200000 || size > 0x200000 - addr)
            return fail(EINVAL);
        for(const uint8_t *prev = p + 32; prev < row; prev += 32) {
            uint32_t base = word(prev + 8), span = word(prev + 12);
            if(!memcmp(prev, row, 8) ||
               (size && span && base < addr + size && addr < base + span))
                return fail(EINVAL);
        }
        uint32_t offset = word(row + 16), length = word(row + 20);
        if(offset == UINT32_MAX && length == UINT32_MAX) continue;
        if(offset != cursor || !length || length > size || (length & 31) ||
           length > bytes - cursor || memcmp(p + cursor, row, 4))
            return fail(EINVAL);
        cursor += length;
    }
    if(cursor != bytes) return fail(EINVAL);
    *unit = (snd_multiunit_t){p, version, count};
    return 0;
}

int snd_multiunit_bank(const snd_multiunit_t *unit, unsigned index, snd_multiunit_bank_t *out) {
    if(!unit || !unit->image || !out || index >= unit->count) return fail(EINVAL);
    const uint8_t *row = unit->image + 32 * (index + 1);
    *out = (snd_multiunit_bank_t){.number=word(row + 4), .address=word(row + 8),
                                  .capacity=word(row + 12)};
    memcpy(out->type, row, 4);
    if(word(row + 16) != UINT32_MAX) {
        out->data = unit->image + word(row + 16);
        out->bytes = word(row + 20);
    }
    return 0;
}

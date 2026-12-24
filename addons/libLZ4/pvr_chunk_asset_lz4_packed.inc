/* KallistiOS ##version##
   Immutable Dreamcast Chunk frames. Use only the pinned raw Block decoder.
   The host verifies the Frame descriptor, blocks and decoded section CRC. */
#include <lz4.h>

#define HISTORY_BYTES 65536u

struct pvr_chunk_asset_lz4_state {
    pvr_chunk_asset_section_t section;
    uint8_t *destination, *scratch;
    uint8_t *history;
    const uint8_t *dictionary;
    size_t dictionary_bytes, block_bytes;
    size_t source_offset, output_offset;
    size_t pending, cursor;
    uint8_t flags;
    bool owns_scratch, complete;
    int error;
};

/* A frame may start on any byte. KOS SH-4 is little endian. */
static uint32_t packed_word(const uint8_t *p) {
    uint32_t word;
    memcpy(&word, p, sizeof(word));
    return word;
}

static int packed_header(const pvr_chunk_asset_section_t *section,
                         const pvr_chunk_asset_lz4_dictionary_t *dictionary,
                         pvr_chunk_asset_lz4_requirements_t *req) {
    const uint8_t *p = section->stored_data;
    if(section->stored_bytes < LZ4F_HEADER_SIZE_MIN || packed_word(p) != LZ4F_MAGICNUMBER ||
       (p[4] & 0xc2) != 0x40 || (p[5] & 0x8f) || p[5] < 0x40)
        goto invalid;
    unsigned flags = p[4];
    size_t header = LZ4F_HEADER_SIZE_MIN + (flags & 8 ? 8 : 0) + (flags & 1 ? 4 : 0);
    if(header > section->stored_bytes)
        goto invalid;
    if(flags & 8) {
        uint64_t size;
        memcpy(&size, p + 6, sizeof(size));
        if(size && size != section->decoded_bytes)
            goto invalid;
    }
    if((flags & 1 ? packed_word(p + header - 5) : 0) != section->dictionary_id)
        goto invalid;

    /* BD codes 4 through 7 select 64 KiB, 256 KiB, 1 MiB and 4 MiB. */
    size_t block = 65536u << (2 * ((p[5] >> 4) - 4));
    bool independent = flags & 32;
    *req = (pvr_chunk_asset_lz4_requirements_t) {
        .stored_bytes = section->stored_bytes,
        .decoded_bytes = section->decoded_bytes,
        .dictionary_bytes = section->dictionary_id ? dictionary->size : 0,
        .block_bytes = block, .independent_blocks = independent,
        .scratch_bytes = block + (!independent && section->dictionary_id ? HISTORY_BYTES : 0)
    };
    return (int)header;
invalid:
    errno = EILSEQ;
    return -1;
}

int pvr_chunk_asset_lz4_get_requirements(
    const pvr_chunk_asset_section_t *section,
    const pvr_chunk_asset_lz4_dictionary_t *dictionary,
    pvr_chunk_asset_lz4_requirements_t *requirements) {
    if(!requirements) {
        errno = EINVAL;
        return -1;
    }
    if(validate_section(section, dictionary) < 0)
        return -1;
    return packed_header(section, dictionary, requirements) < 0 ? -1 : 0;
}

static int prepare_packed(pvr_chunk_asset_lz4_state_t *s,
                          const pvr_chunk_asset_section_t *section, void *destination,
                          size_t bytes, const pvr_chunk_asset_lz4_dictionary_t *dictionary,
                          const pvr_chunk_asset_lz4_limits_t *limits,
                          void *scratch, size_t capacity, bool incremental) {
    if(validate_buffers(section, destination, bytes, dictionary) < 0)
        return -1;
    pvr_chunk_asset_lz4_requirements_t req;
    int header = packed_header(section, dictionary, &req);
    if(header < 0)
        return -1;
    if((!scratch && capacity) || (scratch && (!capacity || ((uintptr_t)scratch & 3) ||
       ranges_overlap(scratch, capacity, destination, bytes) ||
       ranges_overlap(scratch, capacity, section->stored_data, section->stored_bytes) ||
       (req.dictionary_bytes && ranges_overlap(scratch, capacity, dictionary->data,
                                               req.dictionary_bytes))))) {
        errno = EINVAL;
        return -1;
    }
    if((scratch && capacity < req.scratch_bytes) || (limits &&
       ((limits->max_block_bytes && req.block_bytes > limits->max_block_bytes) ||
        (limits->max_scratch_bytes && req.scratch_bytes > limits->max_scratch_bytes) ||
        (limits->require_independent_blocks && !req.independent_blocks)))) {
        errno = EFBIG;
        return -1;
    }
    s->section = *section;
    s->destination = destination;
    s->source_offset = header;
    s->flags = ((const uint8_t *)section->stored_data)[4];
    s->block_bytes = req.block_bytes;
    if(req.dictionary_bytes) {
        s->dictionary_bytes = req.dictionary_bytes < HISTORY_BYTES ?
                              req.dictionary_bytes : HISTORY_BYTES;
        s->dictionary = (const uint8_t *)dictionary->data +
                        (req.dictionary_bytes - s->dictionary_bytes);
    }
    s->scratch = scratch;
    /* A synchronous decode always has room for the entire next output block.
       Only a linked external dictionary can need additional history storage. */
    size_t needed = incremental ? req.scratch_bytes : req.scratch_bytes - req.block_bytes;
    if(!scratch && needed) {
        s->scratch = malloc(needed);
        if(!s->scratch) {
            errno = ENOMEM;
            return -1;
        }
        s->owns_scratch = true;
    }
    if(!req.independent_blocks && req.dictionary_bytes)
        s->history = s->scratch + (incremental ? req.block_bytes : 0);
    return 0;
}

pvr_chunk_asset_lz4_state_t *pvr_chunk_asset_lz4_state_create_with_scratch(
    const pvr_chunk_asset_section_t *section, void *destination, size_t bytes,
    const pvr_chunk_asset_lz4_dictionary_t *dictionary,
    const pvr_chunk_asset_lz4_limits_t *limits, void *scratch, size_t capacity) {
    pvr_chunk_asset_lz4_state_t *s = calloc(1, sizeof(*s));
    if(!s) {
        errno = ENOMEM;
        return NULL;
    }
    if(prepare_packed(s, section, destination, bytes, dictionary, limits,
                      scratch, capacity, true) < 0) {
        free(s);
        return NULL;
    }
    return s;
}

void pvr_chunk_asset_lz4_state_destroy(pvr_chunk_asset_lz4_state_t *s) {
    if(s && s->owns_scratch)
        free(s->scratch);
    free(s);
}

static int unpack_block(pvr_chunk_asset_lz4_state_t *s, const uint8_t *src,
                        size_t n, uint8_t *out, size_t room) {
    const uint8_t *dict = s->dictionary;
    size_t length = s->dictionary_bytes;
    if(!(s->flags & 32) && s->output_offset) {
        size_t prev = s->output_offset;
        if(length && prev < HISTORY_BYTES) {
            /* A short first block can leave references into both the
               dictionary tail and the contiguous output prefix. */
            size_t take = HISTORY_BYTES - prev;
            if(take > length) take = length;
            uint8_t *history = s->history;
            memcpy(history, dict + (length - take), take);
            memcpy(history + take, s->destination, prev);
            dict = history;
            length = take + prev;
        }
        else {
            length = prev < HISTORY_BYTES ? prev : HISTORY_BYTES;
            dict = s->destination + (prev - length);
        }
    }
    return LZ4_decompress_safe_usingDict((const char *)src, (char *)out,
                                        (int)n, (int)room, (const char *)dict, (int)length);
}

int pvr_chunk_asset_lz4_state_step(pvr_chunk_asset_lz4_state_t *s, size_t budget) {
    if(!s || !budget) {
        errno = EINVAL;
        return -1;
    }
    if(s->error) {
        errno = s->error;
        return -1;
    }
    const uint8_t *src = s->section.stored_data;
    while(!s->complete) {
        if(s->pending) {
            size_t take = budget < s->pending ? budget : s->pending;
            memcpy(s->destination + s->output_offset, s->scratch + s->cursor, take);
            s->cursor += take;
            s->pending -= take;
            s->output_offset += take;
            budget -= take;
        }
        size_t remaining = s->section.decoded_bytes - s->output_offset;
        if(!budget && remaining)
            return PVR_CHUNK_ASSET_LZ4_MORE;
        if(s->section.stored_bytes - s->source_offset < 4)
            goto invalid;
        uint32_t word = packed_word(src + s->source_offset);
        s->source_offset += 4;
        size_t left = s->section.stored_bytes - s->source_offset;
        if(!word) {
            if(remaining || left != (s->flags & 4 ? 4u : 0u))
                goto invalid;
            s->source_offset += left;
            s->complete = true;
            break;
        }
        size_t n = word & UINT32_C(0x7fffffff);
        size_t trailer = s->flags & 16 ? 4 : 0;
        if(n > s->block_bytes || n > left || trailer > left - n)
            goto invalid;
        const uint8_t *payload = src + s->source_offset;
        s->source_offset += n + trailer;
        size_t room = remaining < s->block_bytes ? remaining : s->block_bytes;
        bool raw = word >> 31;
        if(raw && n > room)
            goto invalid;
        bool stage = budget < (raw ? n : room);
        uint8_t *dst = stage ? s->scratch : s->destination + s->output_offset;
        if(raw)
            memcpy(dst, payload, n);
        else {
            int bytes = unpack_block(s, payload, n, dst, room);
            if(bytes < 0)
                goto invalid;
            n = (size_t)bytes;
        }
        if(stage) {
            s->cursor = 0;
            s->pending = n;
        }
        else {
            s->output_offset += n;
            budget -= n;
        }
    }
    return PVR_CHUNK_ASSET_LZ4_COMPLETE;
invalid:
    s->error = EILSEQ;
    errno = EILSEQ;
    return -1;
}

static int direct(const pvr_chunk_asset_section_t *section, void *destination,
                  size_t bytes, void *dictionary, bool loader_crc) {
    (void)loader_crc;
    pvr_chunk_asset_lz4_state_t s = {0};
    if(prepare_packed(&s, section, destination, bytes, dictionary, NULL, NULL, 0, false) < 0)
        return -1;
    int status = pvr_chunk_asset_lz4_state_step(&s, bytes);
    if(s.owns_scratch)
        free(s.scratch);
    return status == PVR_CHUNK_ASSET_LZ4_COMPLETE ? 0 : -1;
}

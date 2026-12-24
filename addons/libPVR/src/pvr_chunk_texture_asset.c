/* KallistiOS ##version##

   dc/pvr/pvr_chunk_texture_asset.c
   Copyright (C) 2026 Joseph Black
*/

#include "pvr_asset_internal.h"
#include <dc/pvr_chunk_asset.h>
#include <dc/pvr_texture_archive.h>

#include <errno.h>
#include <stdint.h>
#include <string.h>

enum {
    HEADER_ENTRIES_CRC_OFFSET = 24,
    HEADER_DATA_CRC_OFFSET = 28,
    HEADER_RESERVED_OFFSET = 32,
    HEADER_CRC_OFFSET = 60,
    HEADER_CRC_BYTES = 60,
    ENTRY_RESERVED_OFFSET = 24
};

static const size_t mip_offset_16bpp[] = {
    0x00006, 0x00008, 0x00010, 0x00030, 0x000b0, 0x002b0,
    0x00ab0, 0x02ab0, 0x0aab0, 0x2aab0, 0xaaab0
};

static uint16_t read_le16(const uint8_t *bytes) {
    return (uint16_t)bytes[0] | (uint16_t)((uint16_t)bytes[1] << 8);
}

static uint32_t read_le32(const uint8_t *bytes) {
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static uint32_t crc32_bytes(const void *data, size_t size) {
    const uint8_t *bytes = data;
    uint32_t crc = UINT32_MAX;
    size_t index;

    for(index = 0; index < size; ++index) {
        unsigned bit;

        crc ^= bytes[index];
        for(bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^
                  (UINT32_C(0xedb88320) &
                   (uint32_t)-(int32_t)(crc & 1u));
    }
    return ~crc;
}

static int power_of_two_dimension(uint32_t value) {
    return value >= 8u && value <= 1024u && !(value & (value - 1u));
}

static uint32_t bits_per_pixel(pvr_txr_surface_format_t format) {
    if(format == PVR_TXR_SURFACE_PAL4BPP)
        return 4u;
    if(format == PVR_TXR_SURFACE_PAL8BPP)
        return 8u;
    return 16u;
}

static uint32_t integer_log2(uint32_t value) {
    uint32_t result = 0;

    while(value > 1u) {
        value >>= 1;
        ++result;
    }
    return result;
}

static int expected_image_size(uint32_t width, uint32_t height,
                               pvr_txr_surface_format_t format,
                               pvr_txr_surface_layout_t layout,
                               int mipmapped, uint16_t codebook_entries,
                               size_t *byte_size) {
    uint32_t bpp;
    size_t data_size;
    size_t codebook_size = 0;

    if(format < PVR_TXR_SURFACE_ARGB1555 ||
       format > PVR_TXR_SURFACE_PAL8BPP ||
       layout < PVR_TXR_SURFACE_TWIDDLED ||
       layout > PVR_TXR_SURFACE_VQ) {
        errno = EILSEQ;
        return -1;
    }
    if(layout == PVR_TXR_SURFACE_STRIDE) {
        if(width < 32u || width > 992u || (width & 31u) ||
           !power_of_two_dimension(height)) {
            errno = EILSEQ;
            return -1;
        }
    }
    else if(!power_of_two_dimension(width) ||
            !power_of_two_dimension(height)) {
        errno = EILSEQ;
        return -1;
    }
    if((format == PVR_TXR_SURFACE_PAL4BPP ||
        format == PVR_TXR_SURFACE_PAL8BPP) &&
       layout != PVR_TXR_SURFACE_TWIDDLED &&
       layout != PVR_TXR_SURFACE_VQ) {
        errno = EILSEQ;
        return -1;
    }
    if(layout == PVR_TXR_SURFACE_VQ) {
        if(!codebook_entries || codebook_entries > 256u) {
            errno = EILSEQ;
            return -1;
        }
        codebook_size = (size_t)codebook_entries * 8u;
    }
    else if(codebook_entries) {
        errno = EILSEQ;
        return -1;
    }
    if(mipmapped &&
       (width != height ||
        (layout != PVR_TXR_SURFACE_TWIDDLED &&
         layout != PVR_TXR_SURFACE_VQ))) {
        errno = EILSEQ;
        return -1;
    }

    bpp = bits_per_pixel(format);
    data_size = ((size_t)width * height * bpp + 7u) / 8u;
    if(mipmapped) {
        size_t offset = mip_offset_16bpp[integer_log2(width)];

        if(format == PVR_TXR_SURFACE_PAL4BPP)
            offset /= 4u;
        else if(format == PVR_TXR_SURFACE_PAL8BPP)
            offset /= 2u;
        data_size += offset;
    }
    /* One index per eight bytes, including a partial final PAL4 vector. */
    if(layout == PVR_TXR_SURFACE_VQ)
        data_size = (data_size + 7u) / 8u;
    *byte_size = codebook_size + data_size;
    return 0;
}

static bool valid_layout(const uint8_t *encoded) {
    uint16_t flags = read_le16(encoded + 8);
    size_t size;

    return !(flags & ~PVR_CHUNK_TEXTURE_IMAGE_MIPMAPPED) &&
           expected_image_size(read_le16(encoded + 4), read_le16(encoded + 6),
                               encoded[2], encoded[3],
                               flags & PVR_CHUNK_TEXTURE_IMAGE_MIPMAPPED,
                               read_le16(encoded + 10), &size) == 0 &&
           size == read_le32(encoded + 16);
}

/* Both views admit the immutable table before any lookups. */
static void decode_entry(const uint8_t *encoded, pvr_chunk_texture_image_t *image) {
    *image = (pvr_chunk_texture_image_t){
        .identifier = read_le16(encoded),
        .format = (pvr_txr_surface_format_t)encoded[2],
        .layout = (pvr_txr_surface_layout_t)encoded[3],
        .width = read_le16(encoded + 4),
        .height = read_le16(encoded + 6),
        .mipmapped = (read_le16(encoded + 8) & PVR_CHUNK_TEXTURE_IMAGE_MIPMAPPED) != 0,
        .codebook_entries = read_le16(encoded + 10),
        .data_size = read_le32(encoded + 16)
    };
}

static void entry_at(const pvr_chunk_texture_section_view_t *view,
                     size_t index, pvr_chunk_texture_image_t *image) {
    const uint8_t *encoded = (const uint8_t *)view->entries +
        index * PVR_CHUNK_TEXTURE_SECTION_ENTRY_BYTES;

    decode_entry(encoded, image);
    image->data = (const uint8_t *)view->data + read_le32(encoded + 12);
}

static int checked_view(const pvr_chunk_texture_section_view_t *view,
                        pvr_chunk_texture_section_view_t *checked) {
    if(!view || !checked || !view->data) {
        errno = EINVAL;
        return -1;
    }
    return PVR_RECHECK(view, checked,
           pvr_chunk_texture_section_open(view->data, view->size, checked));
}

static int check_header(const uint8_t *bytes, size_t size,
                        uint32_t *count, uint32_t *start) {
    uint32_t file_bytes, entry_count, data_offset;
    size_t entries_bytes;

    if(size < PVR_CHUNK_TEXTURE_SECTION_HEADER_BYTES ||
       read_le32(bytes) != PVR_CHUNK_TEXTURE_SECTION_MAGIC ||
       PVR_ASSET_INVALID(read_le16(bytes + 4) != PVR_CHUNK_TEXTURE_SECTION_RESERVED) ||
       read_le16(bytes + 6) != PVR_CHUNK_TEXTURE_SECTION_HEADER_BYTES ||
       read_le16(bytes + 16) != PVR_CHUNK_TEXTURE_SECTION_ENTRY_BYTES ||
       PVR_ASSET_INVALID(read_le16(bytes + 18)) ||
       PVR_ASSET_INVALID(memcmp(bytes + HEADER_RESERVED_OFFSET,
              (const uint8_t[HEADER_CRC_OFFSET - HEADER_RESERVED_OFFSET]){0},
              HEADER_CRC_OFFSET - HEADER_RESERVED_OFFSET)) ||
       PVR_ASSET_INVALID(read_le32(bytes + HEADER_CRC_OFFSET) !=
           crc32_bytes(bytes, HEADER_CRC_BYTES))) {
        errno = EILSEQ;
        return -1;
    }

    file_bytes = read_le32(bytes + 8);
    entry_count = read_le32(bytes + 12);
    data_offset = read_le32(bytes + 20);
    if(file_bytes != size || !entry_count ||
       entry_count > PVR_CHUNK_TEXTURE_IDENTIFIER_MAX + 1u) {
        errno = EILSEQ;
        return -1;
    }
    entries_bytes = (size_t)entry_count *
                    PVR_CHUNK_TEXTURE_SECTION_ENTRY_BYTES;
    if(data_offset < PVR_CHUNK_TEXTURE_SECTION_HEADER_BYTES ||
       entries_bytes > data_offset - PVR_CHUNK_TEXTURE_SECTION_HEADER_BYTES ||
       (data_offset & 31u) || data_offset >= file_bytes) {
        errno = EILSEQ;
        return -1;
    }
    *count = entry_count;
    *start = data_offset;
    return 0;
}

/* A streamed archive checks the selected image when its bytes arrive. */
static int check_entries(const uint8_t *entries, uint32_t entry_count,
                         uint32_t data_offset, uint32_t file_bytes,
                         const uint8_t *bytes) {
    size_t previous_end = data_offset;
    uint16_t previous_identifier = 0;

    for(size_t index = 0; index < entry_count; ++index) {
        const uint8_t *encoded = entries +
            index * PVR_CHUNK_TEXTURE_SECTION_ENTRY_BYTES;
        uint16_t identifier = read_le16(encoded);
        uint32_t offset = read_le32(encoded + 12);
        uint32_t byte_count = read_le32(encoded + 16);

        if(identifier > PVR_CHUNK_TEXTURE_IDENTIFIER_MAX ||
           (index && identifier <= previous_identifier) ||
           memcmp(encoded + ENTRY_RESERVED_OFFSET,
                  (const uint8_t[PVR_CHUNK_TEXTURE_SECTION_ENTRY_BYTES -
                                 ENTRY_RESERVED_OFFSET]){0},
                  PVR_CHUNK_TEXTURE_SECTION_ENTRY_BYTES -
                      ENTRY_RESERVED_OFFSET) ||
           !byte_count || (offset & 31u) || offset < previous_end ||
           offset > file_bytes ||
           byte_count > file_bytes - offset ||
           (bytes && PVR_ASSET_INVALID(read_le32(encoded + 20) !=
                     crc32_bytes(bytes + offset, byte_count))) ||
           !valid_layout(encoded)) {
            errno = EILSEQ;
            return -1;
        }
        previous_identifier = identifier;
        previous_end = (size_t)offset + byte_count;
    }
    return 0;
}

int pvr_chunk_texture_section_open(
        const void *data, size_t size,
        pvr_chunk_texture_section_view_t *view) {
    const uint8_t *bytes = data;
    uint32_t count, start;

    if(!data || !view) {
        errno = EINVAL;
        return -1;
    }
    if(check_header(bytes, size, &count, &start) < 0)
        return -1;
    const uint8_t *entries = bytes + PVR_CHUNK_TEXTURE_SECTION_HEADER_BYTES;
    if(PVR_ASSET_INVALID(read_le32(bytes + HEADER_ENTRIES_CRC_OFFSET) !=
           crc32_bytes(entries, count * PVR_CHUNK_TEXTURE_SECTION_ENTRY_BYTES)) ||
       PVR_ASSET_INVALID(read_le32(bytes + HEADER_DATA_CRC_OFFSET) !=
           crc32_bytes(bytes + start, size - start))) {
        errno = EILSEQ;
        return -1;
    }
    if(PVR_ASSET_INVALID(check_entries(entries, count, start, size, bytes) < 0))
        return -1;
    *view = (pvr_chunk_texture_section_view_t){
        .data = data, .size = size, .entries = entries,
        .entry_count = count, .reserved = PVR_CHUNK_TEXTURE_SECTION_RESERVED
    };
    return 0;
}

int pvr_chunk_texture_section_entry_get(
        const pvr_chunk_texture_section_view_t *view, size_t index,
        pvr_chunk_texture_image_t *image) {
    pvr_chunk_texture_section_view_t checked;

    if(image)
        memset(image, 0, sizeof(*image));
    if(!image) {
        errno = EINVAL;
        return -1;
    }
    if(checked_view(view, &checked) < 0)
        return -1;
    if(index >= checked.entry_count) {
        errno = ENOENT;
        return -1;
    }
    entry_at(&checked, index, image);
    return 0;
}

static size_t find_index(const uint8_t *entries, size_t count, uint16_t identifier) {
    size_t lower = 0, upper = count;

    while(lower < upper) {
        size_t middle = lower + (upper - lower) / 2u;
        const uint8_t *encoded = entries +
            middle * PVR_CHUNK_TEXTURE_SECTION_ENTRY_BYTES;

        if(read_le16(encoded) < identifier)
            lower = middle + 1u;
        else
            upper = middle;
    }
    if(lower < count && read_le16(entries +
            lower * PVR_CHUNK_TEXTURE_SECTION_ENTRY_BYTES) == identifier)
        return lower;
    return count;
}

int pvr_chunk_texture_section_find(
        const pvr_chunk_texture_section_view_t *view, uint16_t identifier,
        pvr_chunk_texture_image_t *image) {
    pvr_chunk_texture_section_view_t checked;
    size_t index;

    if(image)
        memset(image, 0, sizeof(*image));
    if(!image) {
        errno = EINVAL;
        return -1;
    }
    if(identifier > PVR_CHUNK_TEXTURE_IDENTIFIER_MAX) {
        errno = ERANGE;
        return -1;
    }
    if(checked_view(view, &checked) < 0)
        return -1;
    index = find_index(checked.entries, checked.entry_count, identifier);
    if(index == checked.entry_count) {
        errno = ENOENT;
        return -1;
    }
    entry_at(&checked, index, image);
    return 0;
}

static int read_exact(pvr_txr_archive_reader_t reader, void *context,
                      uint32_t offset, uint8_t *dst, size_t size) {
    while(size) {
        ptrdiff_t n = reader(context, offset, dst, size);
        if(n <= 0 || (size_t)n > size) {
            errno = EIO;
            return -1;
        }
        dst += n;
        offset += n;
        size -= n;
    }
    return 0;
}

/* PVMH rows are in model order. Their IDs select physical PVRT ordinals.
   Normalize plain PVM headers once. KOSX supplies the same index directly
   for sparse game IDs and layouts without a standard category code. */
enum {
    NAMES = 1, CATEGORY = 2, STATUS = 4, GLOBAL = 8,
    BANK = 0x400, PALETTES = 0x800, ROW_BYTES = 32
};

static int malformed(void) {
    errno = EILSEQ;
    return -1;
}

static void put16(uint8_t *p, unsigned n) {
    p[0] = n;
    p[1] = n >> 8;
}

static void put32(uint8_t *p, uint32_t n) {
    put16(p, n);
    put16(p + 2, n >> 16);
}

static int pvm_image(uint8_t *row, const uint8_t *h, uint32_t offset) {
    unsigned w = read_le16(h + 12), height = read_le16(h + 14);
    unsigned kind = h[9], layout = PVR_TXR_SURFACE_TWIDDLED;
    unsigned cb = 0, prefix = 0;
    bool mip = false;
    size_t size;

    switch(kind) {
        case 1: case 5: case 7: case 13: break;
        case 2: case 6: case 8: mip = true; prefix = 4; break;
        case 18: mip = true; break;
        case 9: layout = PVR_TXR_SURFACE_LINEAR; break;
        case 3: case 4: case 16: case 17:
            layout = PVR_TXR_SURFACE_VQ;
            mip = kind == 4 || kind == 17;
            cb = 256;
            if(kind >= 16) {
                if(w <= 16) cb = 16;
                else if(w <= 32) cb = mip ? 64 : 32;
                else if(w <= 64 && !mip) cb = 128;
            }
            break;
        default:
            errno = ENOTSUP;
            return -1;
    }
    if(expected_image_size(w, height, h[8], layout, mip, cb, &size) ||
       size < prefix || size - prefix > read_le32(h + 4) - 8)
        return malformed();
    row[2] = h[8];
    row[3] = layout;
    put16(row + 4, w);
    put16(row + 6, height);
    put16(row + 8, mip);
    put16(row + 10, cb);
    put32(row + 12, offset + 16);
    put32(row + 16, size);
    row[31] = prefix;
    return 0;
}

static int pvm_directory(pvr_txr_archive_t *a, uint8_t *rows, size_t first,
                         size_t end, bool indexed) {
    const uint8_t *base = a->directory;
    unsigned flags = a->flags;

    for(size_t i = 0; i < a->count; ++i) {
        const uint8_t *item = base + 12 + i * a->stride;
        unsigned id = read_le16(item);
        if(id >= a->count)
            return malformed();
        uint8_t *row = rows + ROW_BYTES * (indexed ? i : id);
        if(indexed) {
            uint32_t pos = read_le32(row + 12), size = read_le32(row + 16);
            uint32_t span = read_le32(row + 20), colors = read_le32(row + 24);
            unsigned n = read_le16(row + 28);
            unsigned limit = row[2] == PVR_TXR_SURFACE_PAL4BPP ? 16 :
                             row[2] == PVR_TXR_SURFACE_PAL8BPP ? 256 : 0;
            if(pos < first + 16 || pos > end || size > end - pos || row[31] ||
               (span && ((pos & 2047) || (span & 2047) || span < size ||
                         span - size >= 2048 || span > end - pos)) ||
               (pos & 31) || !valid_layout(row) ||
               read_le16(row) > PVR_CHUNK_TEXTURE_IDENTIFIER_MAX ||
               (i && read_le16(row - ROW_BYTES) >= read_le16(row)) ||
               n > limit || (!n != !limit) || colors > first ||
               n * 4u > first - colors || row[30] * limit >= 1024)
                return malformed();
            continue;
        }
        if(row[31])
            return malformed();
        row[31] = 1; /* Mark visited until pvm_image supplies the prefix. */
        put16(row, id);
        if(flags & BANK)
            row[30] = item[a->stride - 1] >> 2;
    }
    return 0;
}

static int pvm_palettes(pvr_txr_archive_t *a, uint8_t *rows, size_t at,
                        size_t first, uint8_t *extra, size_t remaining) {
    while(at < first) {
        if(first - at < 8)
            return malformed();
        const uint8_t *chunk = a->directory + at;
        uint32_t len = read_le32(chunk + 4);
        if(len > first - at - 8)
            return malformed();
        at += 8 + len;
        if(memcmp(chunk, "PVPL", 4))
            continue;
        if(len < 8)
            return malformed();
        unsigned format = read_le16(chunk + 8), bank = read_le16(chunk + 10);
        unsigned start = read_le16(chunk + 12), n = read_le16(chunk + 14);
        unsigned width = format == 3 || format == 6 ? 4 : 2;
        if((format > 3 && format != 6) || bank >= 64 || !n ||
           bank * 16 + start + n > 1024 || n * width > len - 8)
            return malformed();
        const uint8_t *colors = chunk + 16;
        if(width == 2) {
            if(remaining < 4 * n)
                return malformed();
            remaining -= 4 * n;
            for(unsigned i = 0; i < n; ++i) {
                unsigned c = read_le16(colors + 2 * i);
                unsigned r = c >> (format == 1 ? 11 : 10) & 31;
                unsigned g = c >> 5 & (format == 1 ? 63 : 31);
                unsigned b = c & 31;
                uint32_t argb = format == 2 ?
                    ((c & 0xf000) << 12 | (c & 0xf00) << 8 |
                     (c & 0xf0) << 4 | (c & 15)) * 17u :
                    ((format || c & 0x8000 ? 255u : 0u) << 24 |
                     (r * 255 / 31) << 16 | (g * 255 / (format ? 63 : 31)) << 8 |
                     b * 255 / 31);
                put32(extra + 4 * i, argb);
            }
            colors = extra;
            extra += 4 * n;
        }
        for(size_t i = 0; i < a->count; ++i) {
            uint8_t *row = rows + i * ROW_BYTES;
            if(row[2] < PVR_TXR_SURFACE_PAL4BPP || row[30] != bank || start)
                continue;
            unsigned max = row[2] == PVR_TXR_SURFACE_PAL4BPP ? 16 : 256;
            if(n <= max) {
                put32(row + 24, colors - a->directory);
                put16(row + 28, n);
            }
        }
    }
    return 0;
}

static int archive_open_at(pvr_txr_archive_t *archive, uint32_t start,
                         pvr_txr_archive_reader_t read_at, void *context,
                         size_t bytes, void *workspace, size_t capacity,
                         size_t *needed) {
    uint8_t h[16];
    if(!archive || !read_at) {
        errno = EINVAL;
        return -1;
    }
    if(bytes < 28 || bytes > UINT32_MAX)
        return malformed();
    if(read_exact(read_at, context, start, h, 12))
        return -1;
    unsigned flags = read_le16(h + 8), count = read_le16(h + 10);
    unsigned stride = 2 + !!(flags & NAMES) * 28 + !!(flags & CATEGORY) * 2 +
                      !!(flags & STATUS) * 2 + !!(flags & (GLOBAL | BANK)) * 4;
    size_t length = read_le32(h + 4);
    if(memcmp(h, "PVMH", 4) || !count || flags & ~0x1fffu ||
       length < 4 + stride * count || length > bytes - 24)
        return malformed();

    size_t at = length + 8, first = at, extra = 0;
    bool indexed = false;
    /* Locate the first image without reading any texture payload. */
    for(;;) {
        if(bytes - first < 16)
            return malformed();
        if(read_exact(read_at, context, start + first, h, 16))
            return -1;
        size_t n = read_le32(h + 4);
        if(n > bytes - first - 8)
            return malformed();
        if(!memcmp(h, "PVRT", 4))
            break;
        if(first == at && !memcmp(h, "KOSX", 4)) {
            if(n != 8 + ROW_BYTES * count || read_le32(h + 12) != bytes)
                return malformed();
            first = read_le32(h + 8);
            if(first < at + 8 + n || first > bytes - 16)
                return malformed();
            indexed = true;
            break;
        }
        if(!memcmp(h, "PVPL", 4) && read_le16(h + 8) < 3)
            extra += 4u * read_le16(h + 14);
        first += 8 + n;
        if(first > 0x1000000 || extra > 0x1000000)
            return malformed();
    }
    size_t size = first + (indexed ? 0 : count * ROW_BYTES + extra);
    if(needed)
        *needed = size;
    if(!workspace || size > capacity) {
        errno = ENOSPC;
        return -1;
    }
    uint8_t *base = workspace;
    if(read_exact(read_at, context, start, base, first))
        return -1;
    uint8_t *rows = base + (indexed ? at + 16 : first);
    pvr_txr_archive_t a = {
        .read_at = read_at, .context = context, .entries = rows,
        .directory = base, .count = count, .stride = stride, .flags = flags,
        .indexed = indexed, .bytes = bytes, .directory_bytes = size,
        .source_offset = start
    };
    if(!indexed)
        memset(rows, 0, count * ROW_BYTES);
    if((!indexed || KOS_ASSET_CHECKS) && pvm_directory(&a, rows, first, bytes, indexed))
        return -1;

    if(!indexed) {
        size_t pos = first;
        unsigned id = 0;
        while(pos < bytes) {
            if(bytes - pos < 8)
                return malformed();
            if(read_exact(read_at, context, start + pos, h, 8))
                return -1;
            size_t n = read_le32(h + 4);
            if(n > bytes - pos - 8)
                return malformed();
            if(!memcmp(h, "PVRT", 4)) {
                if(id >= count || n < 8)
                    return malformed();
                if(read_exact(read_at, context, start + pos + 8, h + 8, 8) ||
                   pvm_image(rows + ROW_BYTES * id++, h, pos))
                    return -1;
            }
            pos += 8 + n;
        }
        if(id != count || pvm_palettes(&a, rows, at, first, rows + count * ROW_BYTES, extra))
            return malformed();
        for(size_t i = 0; i < count; ++i)
            if(rows[i * ROW_BYTES + 2] == PVR_TXR_SURFACE_PAL8BPP)
                rows[i * ROW_BYTES + 30] >>= 4;
    }
    *archive = a;
    return 0;
}

int pvr_txr_archive_open(pvr_txr_archive_t *archive,
                         pvr_txr_archive_reader_t read_at, void *context,
                         size_t bytes, void *workspace, size_t capacity,
                         size_t *needed) {
    return archive_open_at(archive, 0, read_at, context, bytes, workspace,
                           capacity, needed);
}

int pvr_txr_archive_open_chunk(pvr_txr_archive_t *archive,
                               pvr_txr_archive_reader_t read_at, void *context,
                               size_t bytes, void *workspace, size_t capacity,
                               size_t *needed) {
    enum { HEADER = PVR_CHUNK_ASSET_DIRECTORY_HEADER_BYTES,
           ENTRY = PVR_CHUNK_ASSET_DIRECTORY_ENTRY_BYTES };
    uint8_t block[8 * ENTRY];
    if(!archive || !read_at) {
        errno = EINVAL;
        return -1;
    }
    if(bytes < HEADER || bytes > UINT32_MAX)
        return malformed();
    if(read_exact(read_at, context, 0, block, HEADER))
        return -1;
    size_t count = read_le32(block + 32);
    if(read_le32(block) != PVR_CHUNK_ASSET_DIRECTORY_MAGIC ||
       read_le16(block + 6) != HEADER || read_le32(block + 8) != bytes ||
       read_le32(block + 36) != HEADER || count < 2 ||
       count > (bytes - HEADER) / ENTRY || read_le32(block + 40) != count * ENTRY)
        return malformed();

    /* Only resolve the requested raw subrange. Model loading still owns
       geometry, codec and feature admission. Batch adjacent descriptors. */
    size_t end = HEADER + count * ENTRY;
    for(size_t at = HEADER; at < end;) {
        size_t n = end - at < sizeof(block) ? end - at : sizeof(block);
        if(read_exact(read_at, context, at, block, n))
            return -1;
        for(size_t i = 0; i < n; i += ENTRY) {
            const uint8_t *d = block + i;
            if(read_le32(d) != PVR_CHUNK_ASSET_SECTION_PVM)
                continue;
            if(read_le16(d + 28) != PVR_CHUNK_ASSET_CODEC_RAW) {
                errno = ENOTSUP;
                return -1;
            }
            size_t start = read_le32(d + 8), size = read_le32(d + 12);
            if(start < end || (start & 2047) || start > bytes ||
               size > bytes - start || size != read_le32(d + 16))
                return malformed();
            return archive_open_at(archive, start, read_at, context, size,
                                   workspace, capacity, needed);
        }
        at += n;
    }
    errno = ENOENT;
    return -1;
}

int pvr_txr_archive_info(const pvr_txr_archive_t *archive, size_t ordinal,
                         pvr_txr_archive_info_t *info) {
    if(!archive || !info || ordinal >= archive->count) {
        errno = EINVAL;
        return -1;
    }
    const uint8_t *p = archive->directory + 12 + ordinal * archive->stride;
    unsigned flags = archive->flags;
    unsigned physical = read_le16(p);
    if(physical >= archive->count)
        return malformed();
    *info = (pvr_txr_archive_info_t){.physical = physical};
    info->identifier = read_le16(archive->entries + ROW_BYTES * info->physical);
    p += 2;
    if(flags & NAMES) {
        memcpy(info->name, p, 28);
        p += 28;
    }
    if(flags & CATEGORY) {
        info->category = read_le16(p);
        p += 2;
    }
    if(flags & STATUS) {
        info->status = read_le16(p);
        p += 2;
    }
    if(flags & GLOBAL)
        info->global_index = read_le32(p) & (flags & BANK ? 0x03ffffff : UINT32_MAX);
    return 0;
}

int pvr_txr_archive_get(const pvr_txr_archive_t *archive, size_t index,
                        pvr_txr_archive_entry_t *entry) {
    pvr_txr_archive_entry_t result = {0};
    if(!archive || !archive->entries || !entry) {
        errno = EINVAL;
        return -1;
    }
    if(index >= archive->count) {
        errno = ENOENT;
        return -1;
    }
    const uint8_t *row = archive->entries +
        index * PVR_CHUNK_TEXTURE_SECTION_ENTRY_BYTES;
    decode_entry(row, &result.image);
    result.color_count = read_le16(row + 28);
    result.bank = row[30];
    result.offset = read_le32(row + 12);
    result.dma_bytes = archive->indexed ? read_le32(row + 20) : 0;
    if(result.dma_bytes) {
        size_t pos = result.offset, span = result.dma_bytes, size = result.image.data_size;
        if(!size || size > span || span - size >= 2048 || ((pos | span) & 2047) ||
           pos < archive->directory_bytes + 16 || pos > archive->bytes ||
           span > archive->bytes - pos)
            return malformed();
    }
    if(result.color_count) {
        size_t offset = read_le32(row + 24);
        if(offset > archive->directory_bytes ||
           result.color_count > (archive->directory_bytes - offset) / 4)
            return malformed();
        result.colors = archive->directory + offset;
    }
    *entry = result;
    return 0;
}

static const uint8_t *archive_lookup(const pvr_txr_archive_t *archive,
                                     uint16_t id, size_t *index) {
    if(!archive || !archive->entries || !archive->read_at) {
        errno = EINVAL;
        return NULL;
    }
    *index = find_index(archive->entries, archive->count, id);
    if(*index == archive->count) {
        errno = ENOENT;
        return NULL;
    }
    return archive->entries + *index * PVR_CHUNK_TEXTURE_SECTION_ENTRY_BYTES;
}

int pvr_txr_archive_find(const pvr_txr_archive_t *archive, uint16_t id,
                         pvr_txr_archive_entry_t *entry) {
    size_t index;
    if(!entry) {
        errno = EINVAL;
        return -1;
    }
    if(!archive_lookup(archive, id, &index))
        return -1;
    return pvr_txr_archive_get(archive, index, entry);
}

int pvr_txr_archive_range(const pvr_txr_archive_t *archive, uint16_t id,
                          uint32_t *offset, size_t *bytes) {
    size_t index;
    if(!offset || !bytes) {
        errno = EINVAL;
        return -1;
    }
    const uint8_t *row = archive_lookup(archive, id, &index);
    if(!row)
        return -1;
    if(row[31]) {
        errno = ENOTSUP;
        return -1;
    }
    uint32_t pos = read_le32(row + 12), length = read_le32(row + 16);
    if(pos > archive->bytes || length > archive->bytes - pos)
        return malformed();
    *offset = pos;
    *bytes = length;
    return 0;
}

static int finish_entry(const pvr_txr_archive_t *archive, size_t index,
                        const uint8_t *row, const void *staging, size_t bytes,
                        pvr_txr_archive_entry_t *entry) {
    if(bytes != read_le32(row + 16)) {
        errno = EILSEQ;
        return -1;
    }
    if(pvr_txr_archive_get(archive, index, entry))
        return -1;
    entry->image.data = staging;
    return 0;
}

int pvr_txr_archive_finish(const pvr_txr_archive_t *archive, uint16_t id,
                           const void *staging, size_t bytes,
                           pvr_txr_archive_entry_t *entry) {
    size_t index;
    if(!staging || !entry) {
        errno = EINVAL;
        return -1;
    }
    const uint8_t *row = archive_lookup(archive, id, &index);
    if(!row)
        return -1;
    return finish_entry(archive, index, row, staging, bytes, entry);
}

int pvr_txr_archive_read(const pvr_txr_archive_t *archive, uint16_t id,
                         void *staging, size_t capacity,
                         pvr_txr_archive_entry_t *entry) {
    size_t index;
    if(!staging || !entry) {
        errno = EINVAL;
        return -1;
    }
    const uint8_t *row = archive_lookup(archive, id, &index);
    if(!row)
        return -1;
    size_t bytes = read_le32(row + 16);
    if(capacity < bytes) {
        errno = ENOSPC;
        return -1;
    }
    size_t pos = read_le32(row + 12);
    if(row[31] > bytes || pos > archive->bytes || bytes - row[31] > archive->bytes - pos)
        return malformed();
    if(read_exact(archive->read_at, archive->context, archive->source_offset + pos,
                  (uint8_t *)staging + row[31], bytes - row[31]) < 0)
        return -1;
    if(row[31])
        memset(staging, 0, row[31]);
    return finish_entry(archive, index, row, staging, bytes, entry);
}

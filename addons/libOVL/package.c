/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black
*/
#include <kos/asset_checks.h>
#include "package.h"
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <string.h>

static uint32_t little_endian(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
           (uint32_t)p[3] << 24;
}

static bool zero_bytes(const uint8_t *p, size_t bytes) {
    for(size_t i = 0; i < bytes; ++i)
        if(p[i]) return false;
    return true;
}

static int invalid(void) {
    errno = ENOEXEC;
    return -1;
}

int ovl_package_header(const uint8_t h[OVL_HEADER_BYTES], uint32_t base, uint32_t slot_bytes,
                       uint32_t expected_bytes, ovl_package_t *p) {
    return ovl_package_header_profile(h, base, slot_bytes, expected_bytes, OVL_PROFILE_P1, p);
}

int ovl_package_header_profile(const uint8_t h[OVL_HEADER_BYTES], uint32_t base,
                               uint32_t slot_bytes, uint32_t expected_bytes,
                               uint32_t expected_profile, ovl_package_t *p) {
    if(expected_profile != OVL_PROFILE_P1 && expected_profile != OVL_PROFILE_VM)
        return invalid();
    uint32_t low = expected_profile == OVL_PROFILE_P1 ? 0x8c000000u : 0x1000u;
    uint32_t high = expected_profile == OVL_PROFILE_P1 ? 0x8e000000u : 0x7c000000u;
    uint32_t mask = expected_profile == OVL_PROFILE_P1 ? 31u : 4095u;
    p->compact = !memcmp(h + 4, "PK", 2);
    if(memcmp(h, "DCo@", 4) || (!p->compact && memcmp(h + 4, "EL", 2)) ||
       h[6] != OVL_HEADER_BYTES || h[7] ||
       (KOS_ASSET_CHECKS && little_endian(h + 8)) ||
       little_endian(h + 28) != expected_profile ||
       little_endian(h + 44) != OVL_DESCRIPTOR_BYTES)
        return invalid();
    p->init_offset = little_endian(h + 48);
    p->init_count = little_endian(h + 52);
    p->fini_offset = little_endian(h + 56);
    p->fini_count = little_endian(h + 60);
    p->profile = expected_profile;
    p->count = little_endian(h + 12);
    p->base = little_endian(h + 16);
    p->slot_bytes = little_endian(h + 20);
    p->entry_offset = little_endian(h + 24);
    p->elf_offset = little_endian(h + 32);
    p->elf_bytes = little_endian(h + 36);
    if(!p->count || p->count > OVL_MAX_SEGMENTS ||
       p->base != base || p->slot_bytes != slot_bytes ||
       base < low || base >= high || (base & mask) ||
       !slot_bytes || (slot_bytes & mask) || slot_bytes > OVL_MAX_SLOT_BYTES ||
       slot_bytes > high - base ||
       p->entry_offset >= slot_bytes || (p->entry_offset & 1) ||
       p->elf_offset != OVL_HEADER_BYTES + p->count * OVL_DESCRIPTOR_BYTES ||
       (KOS_ASSET_CHECKS && p->elf_bytes < (p->compact ? 2u : 52u)) ||
       expected_bytes > INT32_MAX ||
       p->elf_offset > expected_bytes ||
       p->elf_bytes != expected_bytes - p->elf_offset ||
       little_endian(h + 40) != expected_bytes)
        return invalid();
    return 0;
}

/* Allocation and snapshot bounds apply before trusting the input. The
   packer proves table placement in initialized, non-executable data. */
static bool table_valid(const ovl_package_t *p, uint32_t start, uint32_t count) {
    if(!count) return !KOS_ASSET_CHECKS || !start;
    if(start > p->slot_bytes || count > (p->slot_bytes - start) / 4) return false;
    if(!KOS_ASSET_CHECKS) return true;
    if(start & 3) return false;
    for(uint32_t i = 0; i < p->count; ++i) {
        const ovl_segment_t *s = &p->segments[i];
        uint32_t offset = start - s->memory_offset;
        if(start >= s->memory_offset && s->permissions == 6 &&
           offset < s->file_bytes && count <= (s->file_bytes - offset) / 4)
            return true;
    }
    return false;
}

int ovl_package_segments(const uint8_t *descriptors, ovl_package_t *p) {
    uint32_t previous_end = 0, previous_page_end = 0, previous_flags = 0;
    uint32_t packed = 0;
    bool entry_found = false;
    uint32_t mask = p->profile == OVL_PROFILE_VM ? 4095u : 31u;

    for(uint32_t i = 0; i < p->count; ++i) {
        const uint8_t *d = descriptors + i * OVL_DESCRIPTOR_BYTES;
        ovl_segment_t *s = &p->segments[i];
        s->memory_offset = little_endian(d);
        s->file_bytes = little_endian(d + 4);
        s->memory_bytes = little_endian(d + 8);
        s->file_offset = little_endian(d + 12);
        s->permissions = little_endian(d + 16);
        /* Scatter and VM preparation happen before the digest is known. */
        if(!s->memory_bytes || s->file_bytes > s->memory_bytes ||
           s->memory_offset > p->slot_bytes ||
           s->memory_bytes > p->slot_bytes - s->memory_offset ||
           s->file_offset > p->elf_bytes ||
           s->file_bytes > p->elf_bytes - s->file_offset)
            return invalid();
        if(KOS_ASSET_CHECKS || p->profile == OVL_PROFILE_VM) {
            if(s->memory_offset < previous_end ||
               (s->permissions != 4 && s->permissions != 5 && s->permissions != 6) ||
               (i && (s->memory_offset & ~mask) < previous_page_end &&
                s->permissions != previous_flags))
                return invalid();
            previous_end = s->memory_offset + s->memory_bytes;
            previous_page_end = (previous_end + mask) & ~mask;
            previous_flags = s->permissions;
        }
        if(!KOS_ASSET_CHECKS) continue;
        uint32_t alignment = little_endian(d + 20);
        if(!zero_bytes(d + 24, 8) ||
           (alignment > 1 && ((alignment & (alignment - 1)) ||
            (((p->base + s->memory_offset) ^ s->file_offset) & (alignment - 1)))))
            return invalid();
        if(p->compact) {
            if(alignment != 1 || s->file_offset != packed) return invalid();
            packed += s->file_bytes;
        }
        if((s->permissions & 1) && p->entry_offset >= s->memory_offset &&
           p->entry_offset - s->memory_offset < s->file_bytes &&
           s->file_bytes - (p->entry_offset - s->memory_offset) >= 2)
            entry_found = true;
    }
    if(!table_valid(p, p->init_offset, p->init_count) ||
       !table_valid(p, p->fini_offset, p->fini_count))
        return invalid();
    if(!KOS_ASSET_CHECKS) return 0;
    if((p->compact && packed != p->elf_bytes) || !entry_found ||
       (p->init_count && p->fini_count &&
        p->init_offset < p->fini_offset + 4 * p->fini_count &&
        p->fini_offset < p->init_offset + 4 * p->init_count))
        return invalid();
    return 0;
}

void ovl_package_scatter(const ovl_package_t *p, uint8_t *slot,
                         uint32_t offset, const uint8_t *data, size_t bytes) {
    uint32_t end = offset + (uint32_t)bytes;
    for(uint32_t i = 0; i < p->count; ++i) {
        const ovl_segment_t *s = &p->segments[i];
        uint32_t first = offset > s->file_offset ? offset : s->file_offset;
        uint32_t last = s->file_offset + s->file_bytes;
        if(last > end) last = end;
        if(first < last)
            memcpy(slot + s->memory_offset + (first - s->file_offset),
                   data + (first - offset), last - first);
    }
}

void ovl_package_zero(const ovl_package_t *p, uint8_t *slot) {
    for(uint32_t i = 0; i < p->count; ++i) {
        const ovl_segment_t *s = &p->segments[i];
        memset(slot + s->memory_offset + s->file_bytes, 0,
               s->memory_bytes - s->file_bytes);
    }
}

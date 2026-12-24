/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black */
#ifndef KOS_LZ4_SEEK_H
#define KOS_LZ4_SEEK_H

#include <kos/cdefs.h>
#include <stddef.h>
#include <stdint.h>

__BEGIN_DECLS

/** Seekable independent KLZS blocks. Link -lLZ4. */
typedef struct lz4_seek lz4_seek_t;

/** Read exactly bytes at an offset relative to this file or archive member.
    Return 0 or -1 with errno. Only called synchronously. */
typedef int (*lz4_seek_reader_t)(void *context, uint32_t offset, void *dst,
                                 size_t bytes);

/** Validate and retain the index for an exact packed extent. The source
    and context must remain valid and immutable until close. One serialized
    owner per handle. NULL on error with errno. */
lz4_seek_t *lz4_seek_open(lz4_seek_reader_t read_at, void *context, uint32_t span);

/** For immutable lz4pack output. Release SH-4 skips content hashes.
    Use the checked open for external or writable input. Same lifetime rules. */
lz4_seek_t *lz4_seek_open_packed(lz4_seek_reader_t read_at, void *context, uint32_t span);
uint32_t lz4_seek_size(const lz4_seek_t *file);
size_t lz4_seek_block_size(const lz4_seek_t *file);

/** Read an exact decoded range. Supply 2 * block_size bytes of disjoint
    scratch, or one block for reads covering only complete blocks. No
    allocations. Returns 0 or -1 with errno. Discard output on failure. */
int lz4_seek_read(const lz4_seek_t *file, uint32_t offset, void *dst,
                  size_t bytes, void *scratch, size_t capacity);
void lz4_seek_close(lz4_seek_t *file);

__END_DECLS
#endif

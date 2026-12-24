/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black */
#ifndef KOS_LZ4_SEEK_ISO_H
#define KOS_LZ4_SEEK_ISO_H

#include <kos/fs.h>
#include <kos/lz4_block_service.h>
#include <kos/lz4_seek.h>

__BEGIN_DECLS

typedef struct lz4_seek_iso lz4_seek_iso_t;

/** Open an exact sector-aligned KLZS extent within a regular /cd file.
    Reads metadata synchronously. Borrow a dedicated open file description
    and a running LZ4_BLOCK_DECODE service through close. Supply a nonzero
    execution timeout in ms per disc request. Serialize all calls from an
    ordinary thread outside the executor. No IRQ or callback use. */
lz4_seek_iso_t *lz4_seek_iso_open(file_t fd, uint32_t base, uint32_t span,
                                  lz4_block_service_t *decoder, uint32_t timeout);

/** For immutable lz4pack output. Release SH-4 skips content hashes.
    Use the checked open for external or writable input. Same lifetime rules. */
lz4_seek_iso_t *lz4_seek_iso_open_packed(file_t fd, uint32_t base, uint32_t span,
                                  lz4_block_service_t *decoder, uint32_t timeout);
uint32_t lz4_seek_iso_size(const lz4_seek_iso_t *stream);

/** Synchronous positioned reader for parsing directories, including indexed PVM.
    Pass the stream as context. Clips at EOF and returns bytes copied, or
    -1 with errno. Reuses the DMA arena and rejects an active range (EBUSY). */
ptrdiff_t lz4_seek_iso_read_at(void *context, uint64_t offset, void *dst, size_t bytes);

/** Start one exact decoded range. Returns 0 on acceptance or -1 with errno.
    Borrow dst (ordinary main RAM) until poll returns nonzero. A failed or
    cancelled range may have modified dst. Discard it in full. */
int lz4_seek_iso_start(lz4_seek_iso_t *stream, uint32_t offset, void *dst, size_t bytes);

/** Pump from the owner thread. Returns 0 pending, 1 complete, -1 with errno
    on failure. Drain before stopping the executor or closing the file. */
int lz4_seek_iso_poll(lz4_seek_iso_t *stream);

/** Request cancellation. Keep polling through retirement, even if DMA or
    decode already started. Close rejects a live range with EBUSY. */
int lz4_seek_iso_cancel(lz4_seek_iso_t *stream);
int lz4_seek_iso_close(lz4_seek_iso_t *stream);

__END_DECLS
#endif

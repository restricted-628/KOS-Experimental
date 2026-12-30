/* KallistiOS ##version##
   Optional resident resource banks. Link -lOVL. */
#ifndef __KOS_OVL_BANK_H
#define __KOS_OVL_BANK_H

#include <kos/cdefs.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

__BEGIN_DECLS

typedef enum {
    OVL_BANK_DATA, OVL_BANK_TEXTURE, OVL_BANK_PALETTE, OVL_BANK_PACKAGE
} ovl_bank_kind_t;

/** Trusted resident directory produced by utils/kos-overlay/bank.py.
    Compile the generated catalog into the game and keep it immutable through
    retirement. Offsets and span are in bytes. Dependencies precede their consumers.
    A package is inert data until explicitly admitted by ovl_load_memory. */
typedef struct ovl_bank_asset {
    uint32_t id, layout;
    ovl_bank_kind_t kind;
    uint32_t offset, span, encoded, bytes, alignment;
    bool compressed;
    const void *texture_key;     /**< Shared resident marker or NULL for private data. */
    const uint32_t *requires_ids;
    size_t required_count;
} ovl_bank_asset_t;

typedef struct ovl_bank_catalog {
    const ovl_bank_asset_t *assets;
    size_t count;
    size_t file_bytes;
} ovl_bank_catalog_t;

/** Reserve returns one owned reference in cookie. A NULL destination means
    an identical published resource was retained. Otherwise provide a private
    writable range until publish or release. The loader never reads the DMA
    destination. Release errors retain ownership.
    All functions run on the calling thread. Never reenter the owner. */
typedef struct ovl_bank_target {
    void *context;
    int (*reserve)(void *context, const ovl_bank_catalog_t *catalog,
                   const ovl_bank_asset_t *asset,
                   void **cookie, void **destination, size_t *capacity);
    /** Reserve may return 1 to require full staging, 0 for native DMA.
        Copy handles a staged block or a final partial sector. */
    int (*copy)(void *context, void *cookie, size_t offset, const void *src, size_t bytes);
    int (*publish)(void *context, void *cookie);
    int (*release)(void *context, void *cookie);
} ovl_bank_target_t;

typedef struct ovl_bank_options {
    size_t ram_limit;             /**< Bank allocation and scratch budget. */
    uint32_t timeout_ms;          /**< Per read execution deadline. */
    ovl_bank_target_t textures;    /**< Optional external texture owner. */
    /** Optional block decoder, e.g. LZ4_decompress_safe. Return decoded bytes. */
    int (*decode)(const char *, char *, int, int);
    bool stage_textures;          /**< Force the staged comparison path. */
} ovl_bank_options_t;

typedef struct ovl_bank_stats {
    size_t ram_bytes, scratch_bytes, direct_bytes, staged_bytes, shared, sectors;
} ovl_bank_stats_t;

typedef struct ovl_bank ovl_bank_t;
typedef struct ovl_bank_group {
    ovl_bank_t *active;
    uint64_t generation;
} ovl_bank_group_t;

typedef struct ovl_bank_token {
    ovl_bank_t *bank;
    struct ovl_bank_token *next;
    uint64_t generation;
} ovl_bank_token_t;

typedef struct ovl_bank_view {
    const ovl_bank_asset_t *asset;
    const void *data;             /**< CPU span of asset->bytes, NULL for textures. */
    void *resource;               /**< Borrowed destination cookie for textures. */
} ovl_bank_view_t;

/** Serialize operations on an ordinary owner thread. Keep the catalog,
    group, callbacks, destination owners and disc mounted through retirement.
    Zero-initialize groups, output pointers and tokens. Prepare performs
    synchronous metadata and reservation work. Pump payload I/O with poll.
    Keep live tokens at stable addresses and never copy them.
    Always retire a non-NULL output, even after a preparation error. */
int ovl_bank_prepare_async(ovl_bank_t **out, const char *path,
                           const ovl_bank_catalog_t *catalog,
                           const ovl_bank_options_t *options);
/** Optional blocking I/O phase on an ordinary worker with exclusive custody
    of a newly prepared bank. Reads consecutive direct assets and stops at a
    staged item or end. Does not invoke any target or decoder. After success
    the owner must poll once to publish this batch before another read-ahead.
    stop may request cancellation. On error retire the bank on its owner.
    Never poll, cancel, query or retire concurrently with this function. */
int ovl_bank_read_ahead(ovl_bank_t *bank, bool (*stop)(void *), void *data);
/** 0 pending, 1 ready, -1 failed. A failure never activates the bank. */
int ovl_bank_poll(ovl_bank_t *bank);
/** Blocking convenience for ordinary threads outside a service carrier. */
int ovl_bank_prepare(ovl_bank_t **out, const char *path,
                     const ovl_bank_catalog_t *catalog, const ovl_bank_options_t *options);
int ovl_bank_get_stats(const ovl_bank_t *bank, ovl_bank_stats_t *stats);
/** Switch only at a scene boundary. Keep the previous bank pointer for retire. */
int ovl_bank_activate(ovl_bank_group_t *group, ovl_bank_t *ready);
/** Explicit drain-first mode. After this call new acquisitions fail until activation. */
int ovl_bank_deactivate(ovl_bank_group_t *group);
int ovl_bank_acquire(ovl_bank_group_t *group, ovl_bank_token_t *token);
int ovl_bank_get(const ovl_bank_token_t *token, uint32_t id, ovl_bank_view_t *view);
int ovl_bank_release(ovl_bank_token_t *token);
/** Cancel requests retirement. It does not release a destination. */
int ovl_bank_cancel(ovl_bank_t *bank);
/** Nonblocking. Retry while *bank remains non-NULL. EBUSY indicates live
    borrowers or an active generation. EAGAIN indicates outstanding I/O. */
int ovl_bank_retire(ovl_bank_t **bank);

__END_DECLS
#endif

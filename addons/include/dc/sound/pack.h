/* KallistiOS ##version## */
/** \file dc/sound/pack.h
    \brief Native mixed sound assets. Serialized caller ownership.
*/
#ifndef __DC_SOUND_PACK_H
#define __DC_SOUND_PACK_H

#include <dc/sound/dsp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

__BEGIN_DECLS

typedef enum snd_asset_type {
    SND_ASSET_DATA = 1, SND_ASSET_WAVE, SND_ASSET_ABK,
    SND_ASSET_ASQ, SND_ASSET_STEMS, SND_ASSET_DSP
} snd_asset_type_t;

/** Return 0 after filling exactly bytes, or -1 with errno. */
typedef int (*snd_asset_reader_t)(void *user, uint32_t offset, void *dst, size_t bytes);

typedef struct snd_pack {
    const uint8_t *image;
    uint32_t size, count, borrows;
    bool project; /**< Immutable build output. Set by the mount functions. */
} snd_pack_t;

typedef struct snd_asset {
    snd_pack_t *owner;
    const uint8_t *data;
    uint32_t bytes, id;
    snd_asset_type_t type;
    uint8_t volume, pan, group, variation;
} snd_asset_t;

/** Start with zeroed objects. Keep the image immutable while mounted.
    Use host-verified pack output on Dreamcast. Reload fails with EBUSY while borrowed.
    The caller owns the image even after unmount. */
int snd_pack_mount(snd_pack_t *pack, const void *image, size_t bytes);
/** Only for immutable output of aica.py pack. The host checks the directory
    and every DSP preset. Runtime ownership and upload checks are unchanged. */
int snd_pack_mount_project(snd_pack_t *pack, const void *image, size_t bytes);
int snd_pack_unmount(snd_pack_t *pack);
/** A successful borrow must be released exactly once on the same object.
    Never release while an upload, player or pending callback can use data. */
int snd_pack_get(snd_pack_t *pack, uint32_t id, snd_asset_t *asset);
/** Select the Nth matching cue modulo the number of choices. A game can
    supply a counter or its own random value. Borrow rules match snd_pack_get. */
int snd_pack_select(snd_pack_t *pack, snd_asset_type_t type, uint8_t group,
                    uint8_t variation, uint32_t choice, snd_asset_t *asset);
int snd_pack_release(snd_asset_t *asset);

typedef struct snd_pack_request {
    uint32_t id;
    snd_asset_type_t type;
} snd_pack_request_t;

/** Borrow a typed set, for example a bank, sequence and DSP program. Supply
    count distinct zeroed asset slots. On failure no new loans remain. Keep
    the set through the final use by every consumer. Release validates all
    slots against the same owner before returning any loan. */
int snd_pack_get_set(snd_pack_t *, const snd_pack_request_t *, snd_asset_t *, size_t count);
int snd_pack_release_set(snd_pack_t *, snd_asset_t *, size_t count);

/** Borrowed view of a multi-unit map (SMLT 2 or 0x101). Bank payloads
    are opaque. Keep the source image immutable and any containing pack
    loan live through the last use. No transfer or hardware registration. */
typedef struct snd_multiunit {
    const uint8_t *image;
    uint32_t version, count;
} snd_multiunit_t;

typedef struct snd_multiunit_bank {
    char type[5];
    uint32_t number, address, capacity, bytes;
    const uint8_t *data;
} snd_multiunit_bank_t;

int snd_multiunit_open(snd_multiunit_t *, const void *image, size_t bytes);
/** A map-only reservation returns NULL data and zero bytes. Addresses
    describe the original map. Never use them as KOS transfer destinations. */
int snd_multiunit_bank(const snd_multiunit_t *, unsigned index, snd_multiunit_bank_t *);

typedef struct snd_pack_load {
    uint8_t *buffer;
    snd_asset_reader_t read;
    void *user;
    uint32_t size, offset;
    bool project;
} snd_pack_load_t;

/** The staging buffer must be separate from any live image. Service in
    thread context. Each step performs at most one bounded synchronous read.
    On a busy destination, retry the final step after all borrowers leave. */
int snd_pack_begin(snd_pack_load_t *job, void *buffer, size_t capacity,
                   uint32_t bytes, snd_asset_reader_t read, void *user);
/** Incremental loading with the same input contract as snd_pack_mount_project. */
int snd_pack_begin_project(snd_pack_load_t *job, void *buffer, size_t capacity,
                           uint32_t bytes, snd_asset_reader_t read, void *user);
/** 1 published, 0 more work, -1 error (job retained until retry or cancel). */
int snd_pack_step(snd_pack_load_t *job, snd_pack_t *pack, size_t budget);
void snd_pack_cancel(snd_pack_load_t *job);

/** Optional joinable staging worker. Start with *loader == NULL. One owner
    serializes these calls in thread context. Keep pack, staging, reader and
    user alive until *loader becomes NULL. Borrowers may keep using the old
    image, but do not remount or unmount it during a load. The worker only
    reads the source and writes private staging. Use a thread-safe reader. */
typedef struct snd_loader snd_loader_t;
int snd_loader_start(snd_loader_t **loader, snd_pack_t *pack, void *staging,
                     size_t capacity, uint32_t bytes, snd_asset_reader_t read,
                     void *user, size_t budget);
/** Worker loading with the same input contract as snd_pack_mount_project. */
int snd_loader_start_project(snd_loader_t **loader, snd_pack_t *pack, void *staging,
                             size_t capacity, uint32_t bytes, snd_asset_reader_t read,
                             void *user, size_t budget);
/** 0 pending, 1 published, -1 error. Retry EBUSY after borrowers leave.
    Failure with a non-null handle retains all storage until retry or cancel. */
int snd_loader_poll(snd_loader_t **loader);
/** Discard staged data and join. May block until a synchronous read returns.
    On join failure the handle and storage stay live. */
int snd_loader_cancel(snd_loader_t **loader);

/** Decode a preset without changing hardware. Project mounts reuse host validation. Returns preset ID or -1. */
int snd_pack_dsp(const snd_asset_t *asset, snd_dsp_program_t *program,
                 snd_dsp_output_t outputs[SND_DSP_OUTPUT_COUNT]);

__END_DECLS
#endif

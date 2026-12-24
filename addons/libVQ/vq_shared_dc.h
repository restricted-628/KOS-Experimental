/* Optional Dreamcast owner for immutable, exact shared VQ groups. */
#ifndef KOS_LIBVQ_SHARED_DC_H
#define KOS_LIBVQ_SHARED_DC_H

#include <dc/pvr.h>
#include "vq_shared.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct vq_shared_dc vq_shared_dc_t;

typedef struct {
    pvr_ptr_t address;
    unsigned width, height;
    uint32_t format;
} vq_shared_dc_view_t;

/* Scene-thread API. Open copies the prevalidated group once into one VRAM
 * allocation. The caller can release the CPU copy after open returns.
 * All errors are negative errno. Start with a NULL handle. */
int vq_shared_dc_open(vq_shared_dc_t **group, const vq_shared_t *asset);

/* Only for an immutable host-generated group validated by vq_shared_pack_exact
 * or vq_shared_validate. Keeps the same placement and lifetime rules. */
int vq_shared_dc_open_packed(vq_shared_dc_t **group, const vq_shared_t *asset);

/* During scene construction, obtain a sampling address (not a storage
 * pointer). Calling sample pins the entire group. Do not cache the
 * binding across scenes or submit that scene through a different API.
 * This initial owner admits one outstanding scene per group. */
int vq_shared_dc_sample(vq_shared_dc_t *group, size_t index,
                        vq_shared_dc_view_t *view);
/* Finish once for all groups sampled by this scene. On a submission
 * failure, keep the groups pinned: there is no receipt authorizing reuse.
 * Use while PVR is initialized; retire owners before PVR shutdown. */
int vq_shared_dc_finish(vq_shared_dc_t *const *groups, size_t count,
                        pvr_render_ticket_t *ticket);
/* Return -EBUSY until the exact ticket reaches COMPLETE. */
int vq_shared_dc_retire(vq_shared_dc_t *group);
int vq_shared_dc_close(vq_shared_dc_t **group);
size_t vq_shared_dc_reserved_bytes(const vq_shared_dc_t *group);

#ifdef __cplusplus
}
#endif
#endif

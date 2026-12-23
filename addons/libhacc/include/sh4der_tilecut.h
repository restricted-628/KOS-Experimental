/* KallistiOS ##version##
   HACC's tile window, backed by the driver's per-scene region. */
#ifndef SH4DER_TILECUT_H
#define SH4DER_TILECUT_H

#include <dc/pvr.h>
__BEGIN_DECLS

/* One logical window. KOS manages the physical table for each TA bank. */
#define SH4DER_TILECUT_TABLES 1u
typedef struct sh4der_tilecut {
    unsigned n, need, tw, th, cw, ch;
    uintptr_t pass_id; /* Identity only. The pass stays caller-owned. */
} sh4der_tilecut_t;

void sh4der_tilecut_init(sh4der_tilecut_t *cut, unsigned cols, unsigned rows);
unsigned sh4der_tilecut_find(sh4der_tilecut_t *cut);
int sh4der_tilecut_begin(sh4der_tilecut_t *cut, unsigned cols, unsigned rows);
unsigned sh4der_tilecut_end(sh4der_tilecut_t *cut);

/* Shared by hacc_kos.h and the compatibility objects in libPVR. */
int pvr_hacc_begin_rgb565(sh4der_tilecut_t *cut, pvr_ptr_t target, uint32_t width,
                           uint32_t height, uint32_t stride);
int pvr_hacc_finish_tracked(pvr_render_ticket_t *ticket);

__END_DECLS
#endif

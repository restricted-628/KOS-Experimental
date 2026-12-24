/* KallistiOS ##version##
   Package validators run on the host. A view borrows immutable storage for
   its entire lifetime. */
#ifndef PVR_ASSET_INTERNAL_H
#define PVR_ASSET_INTERNAL_H

#include <kos/asset_checks.h>

/* Keep the checks type-checked in both builds. Never wrap I/O or decoding. */
#define PVR_RECHECK(source, dest, check) \
    (KOS_ASSET_CHECKS ? (check) : (*(dest) = *(source), 0))
#define PVR_ASSET_INVALID(test) (KOS_ASSET_CHECKS && (test))

#endif

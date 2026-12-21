/* KallistiOS ##version##
   Optional LZ4 Frame payloads for VMU packages. */
#ifndef KOS_VMU_LZ4_H
#define KOS_VMU_LZ4_H
#include <dc/vmu_pkg.h>
__BEGIN_DECLS

/** Sufficient output capacity for a nonempty save, or zero on error. */
size_t vmu_lz4_bound(size_t bytes);

/** Encode game data into caller storage. Only on success, set pkg->data
    and data_len for vmu_pkg_build(). The package borrows the encoded buffer.
    Input, package and output must be disjoint. A smaller buffer than bound
    is allowed and can fail with ENOSPC. */
int vmu_lz4_pack(vmu_pkg_t *pkg, const void *data, size_t bytes,
                 void *encoded, size_t capacity);

/** After vmu_pkg_parse(), decode exactly the expected game data size.
    Keep the parsed package alive and output disjoint. Discard output on
    failure. No VMU access, format detection or file replacement occurs. */
int vmu_lz4_unpack(const vmu_pkg_t *pkg, void *data, size_t bytes);

__END_DECLS
#endif

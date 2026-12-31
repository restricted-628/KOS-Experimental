/* KallistiOS ##version##
   Compile the actual generated headers and test metadata without a reader. */
#include "overlay.h"
#include "ranges.h"
#include "duplicate.h"
#include <assert.h>
#include <string.h>

static ptrdiff_t no_read(void *ctx, uint64_t at, void *data, size_t size) {
    (void)ctx; (void)at; (void)data; (void)size;
    assert(0 && "unexpected archive I/O");
    return -1;
}

int main(void) {
    struct kosdec_afs a;
    struct kosdec_afs_member m;
    struct kosdec_afs_partition base = {0}, patch = {0};
    struct kosdec_afs_registry registry = {0};
    uint64_t size = afs_overlay.bytes;

    assert(kosdec_afs_open_indexed(&a, no_read, NULL, size - 1, &afs_overlay) == KOSDEC_AFS_INVALID);
    assert(!kosdec_afs_open_indexed(&a, no_read, NULL, size, &afs_overlay));
    assert(!kosdec_afs_get(&a, 0, &m) && !m.has_name_table && !m.offset);
    assert(!kosdec_afs_get(&a, 2, &m) && m.offset && !m.bytes && !strcmp(m.name, "empty.dat"));
    assert(!kosdec_afs_find(&a, "MiX.Case.bin", &m) && m.id == 3 && m.metadata[12] == 10);
    assert(kosdec_afs_find(&a, "mix.case.bin", &m) == KOSDEC_AFS_NOT_FOUND);
    assert(!kosdec_afs_open_indexed(&a, no_read, NULL, size, &afs_duplicate));
    assert(!kosdec_afs_find(&a, "scene.bin", &m) && m.id == 1);
    assert(!kosdec_afs_open_indexed(&a, no_read, NULL, size, &afs_ranges));
    assert(!kosdec_afs_get(&a, 3, &m) && !m.has_name_table && m.bytes == 10);
    assert(kosdec_afs_find(&a, "scene.bin", &m) == KOSDEC_AFS_NOT_FOUND);

    assert(!kosdec_afs_partition_indexed(&base, no_read, NULL, size, "base", NULL, &afs_ranges));
    assert(!kosdec_afs_partition_indexed(&patch, no_read, NULL, size, "patch", NULL, &afs_overlay));
    assert(!kosdec_afs_partition_bind(&registry, 0, &base));
    assert(!kosdec_afs_partition_add(&registry, 0, &patch));
    assert(kosdec_afs_partition_open(&registry, 0, 0, &m) == KOSDEC_AFS_NOT_FOUND);
    assert(!kosdec_afs_partition_open(&registry, 0, 2, &m) && m.archive == &patch.archive);
    assert(!kosdec_afs_partition_pop(&registry, 0));
    assert(!kosdec_afs_partition_open(&registry, 0, 3, &m) && m.archive == &base.archive);
    return 0;
}

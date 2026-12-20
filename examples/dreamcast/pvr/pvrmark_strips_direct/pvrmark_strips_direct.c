/* KallistiOS ##version##

   pvrmark_strips_direct.c
   Copyright (C) 2002 Megan Potter
   Copyright (C) 2024 Falco Girgis
*/

#include "../pvrmark/benchmark.h"

/* A direct rendering target is write-only. Fill all 32 bytes before
   committing it and acquiring the next store queue line. */
static int direct(const pvr_vertex_t *v, unsigned rings) {
    for(unsigned i = 0; i < rings * ROW; ++i) {
        pvr_vertex_t *dst = pvr_dr_target();
        dst->flags = v[i].flags;
        dst->x = v[i].x;
        dst->y = v[i].y;
        dst->z = v[i].z;
        dst->u = dst->v = 0;
        dst->argb = v[i].argb;
        dst->oargb = 0;
        pvr_dr_commit(dst);
    }
    return 0;
}

int main(void) {
    return benchmark("direct", direct, ROW);
}

/* KallistiOS ##version##

   pvrmark_strips.c
   (c)2002 Megan Potter
*/

#include "../pvrmark/benchmark.h"

/* One contiguous submission preserves strip boundaries in the EOL flags. */
static int strips(const pvr_vertex_t *v, unsigned rings) {
    pvr_geometry_sink_t sink;
    if(pvr_geometry_sink_init_current(&sink) < 0)
        return -1;
    return pvr_geometry_sink_emit(&sink, v, rings * ROW);
}

int main(void) {
    return benchmark("strips", strips, ROW);
}

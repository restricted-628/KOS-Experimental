/* KallistiOS ##version##

   pvrmark.c
   (c)2002 Megan Potter
*/

#include "../pvrmark/benchmark.h"

/* Independent triangles repeat two vertices at every shared edge. */
static int triangles(const pvr_vertex_t *v, unsigned rings) {
    alignas(32) pvr_vertex_t triangle[3];
    for(unsigned r = 0; r < rings; ++r, v += ROW) {
        for(unsigned i = 0; i < ROW - 2; ++i) {
            triangle[0] = v[i];
            triangle[1] = v[i + 1];
            triangle[2] = v[i + 2];
            triangle[2].flags = PVR_CMD_VERTEX_EOL;
            if(pvr_prim(triangle, sizeof(triangle)) < 0)
                return -1;
        }
    }
    return 0;
}

int main(void) {
    return benchmark("triangles", triangles, 3 * (ROW - 2));
}

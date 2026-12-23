/* KallistiOS ##version##

   nullptr.c
   (c)2002 Megan Potter
*/

#include <kos.h>

/* This shows how to setup a very simple MMU page mapping handler. When a
   TLB miss of some kind occurs and a page mapping is necessary, this
   handler will be called. The old handler is available as the return
   value from mmu_map_set_callback(), so this lets you chain handlers
   for handling certain regions specially. */

KOS_INIT_FLAGS(INIT_DEFAULT | INIT_MMU | INIT_MALLOCSTATS);

mmupage_t * catchnull(mmucontext_t *unused, int vp) {
    (void)unused;
    printf("Caught us trying to use a bad pointer!\n");
    printf("The pointer page was %08x\n", vp << PAGESIZE_BITS);
    printf("The address of the attempt was %08lx\n",
           CONTEXT_PC(thd_current->context));
    return NULL;
}

int main(int argc, char **argv) {
    /* INIT_DEFAULT already enabled translation. This example deliberately
       triggers a fault and is expected to stop in the exception path. */
    if(!mmu_enabled())
        return 1;
    mmu_mapfunc_t previous = mmu_map_set_callback(catchnull);
    volatile uintptr_t address = 0;
    *(volatile uint16_t *)address = 0;

    /* Unexpectedly mapped. Restore the original handler before returning. */
    mmu_map_set_callback(previous);
    return 1;
}

/* An escape button for examples whose main thread can block on input or a join. */
#ifndef EXAMPLE_QUIT_H
#define EXAMPLE_QUIT_H

#include <dc/maple/controller.h>
#include <kos/thread.h>
#include <stdlib.h>

static void *example_quit_thread(void *arg) {
    (void)arg;
    exit(EXIT_SUCCESS);
}

/* One registration per program. Its Maple worker serializes these calls.
   Shutdown joins that worker, so it must be free to return. */
static void example_quit(uint8_t addr, uint32_t buttons) {
    static bool pending;
    (void)addr;
    (void)buttons;
    if(!pending)
        pending = thd_create(1, example_quit_thread, NULL) != NULL;
}

#endif

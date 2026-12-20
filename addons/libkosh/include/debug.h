/* KallistiOS: opt-in development commands for trusted local consoles. */
#ifndef KOSH_DEBUG_H
#define KOSH_DEBUG_H
#include <kosh/console.h>
__BEGIN_DECLS

typedef struct kosh_debug {
    kosh_console_t *console;
    kosh_serial_t serial;
    int saved_traps;
    bool changed_traps;
} kosh_debug_t;

/* Register heap, device, traps and serial on an application-owned console.
   Zero-initialize once. Use on one thread with Maple initialized.
   Detach before console destruction. Poll serial separately when attached.
   Explicit LCD writes and SCIF line configuration persist after detach. */
int kosh_debug_attach(kosh_debug_t *debug, kosh_console_t *console);
void kosh_debug_detach(kosh_debug_t *debug);

__END_DECLS
#endif

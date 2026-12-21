/* KallistiOS: opt-in user programs on an application-owned console. */
#ifndef KOSH_PROCESS_H
#define KOSH_PROCESS_H
#include <kosh/console.h>
#include <kos/vm_process.h>
__BEGIN_DECLS

typedef struct {
    kosh_console_t *console;
    const vm_process_image_t *images;
    size_t count;
} kosh_process_t;

/** Register run [name]. Zero-initialize the binding and retain the immutable
    image list and payloads until detach. Run on an ordinary thread. Every
    enabled console input can launch these programs, including duplex serial. */
int kosh_process_attach(kosh_process_t *binding, kosh_console_t *console,
                        const vm_process_image_t *images, size_t count);
void kosh_process_detach(kosh_process_t *binding);
__END_DECLS
#endif

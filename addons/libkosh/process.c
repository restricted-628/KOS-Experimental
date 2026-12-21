/* KallistiOS: launch explicitly registered user images only. */
#include <kosh/process.h>
#include <errno.h>
#include <string.h>

static int run(kosh_context_t *ctx, int argc, const char *const argv[], void *data) {
    (void)ctx;
    kosh_process_t *binding = data;
    kosh_console_t *console = binding->console;
    for(size_t i = 0; i < binding->count; ++i) {
        const vm_process_image_t *image = &binding->images[i];
        if(argc == 1) {
            kosh_console_printf(console, "%s\n", image->name);
            continue;
        }
        if(argc != 2 || strcmp(argv[1], image->name))
            continue;
        vm_process_result_t result;
        if(vm_process_run(image, &result) < 0)
            return -1;
        if(result.length)
            kosh_console_printf(console, "%s\n", result.output);
        if(result.paging_error) {
            kosh_console_printf(console, "PID %lu paging error %d at %08lx\n",
                                result.pid, result.paging_error, result.address);
            errno = result.paging_error;
            return -1;
        }
        if(result.exception) {
            kosh_console_printf(console, "PID %lu fault %03lx PC %08lx address %08lx\n",
                                result.pid, result.exception, result.pc, result.address);
            errno = EFAULT;
            return -1;
        }
        kosh_console_printf(console, "PID %lu exited %lu\n", result.pid, result.status);
        return 0;
    }
    if(argc == 1)
        return 0;
    errno = argc == 2 ? ENOENT : EINVAL;
    return -1;
}

int kosh_process_attach(kosh_process_t *binding, kosh_console_t *console,
                        const vm_process_image_t *images, size_t count) {
    if(!binding || !console || !images || !count) {
        errno = EINVAL;
        return -1;
    }
    if(binding->console) {
        errno = EBUSY;
        return -1;
    }
    for(size_t i = 0; i < count; ++i) {
        if(!images[i].name || !*images[i].name) {
            errno = EINVAL;
            return -1;
        }
    }
    if(kosh_command_register(kosh_console_context(console), "run",
                             "run [name]   List or launch registered user programs", run, binding))
        return -1;
    *binding = (kosh_process_t){console, images, count};
    return 0;
}

void kosh_process_detach(kosh_process_t *binding) {
    if(binding && binding->console) {
        kosh_command_unregister(kosh_console_context(binding->console), "run");
        binding->console = NULL;
    }
}

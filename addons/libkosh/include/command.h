/* KallistiOS ##version##
   Caller-driven KOSh command contexts. Copyright (C) 2026 Joseph Black. */
#ifndef KOSH_COMMAND_H
#define KOSH_COMMAND_H
#include <sys/cdefs.h>
#include <stddef.h>
__BEGIN_DECLS

#define KOSH_COMMAND_MAX_LINE 255u
#define KOSH_COMMAND_MAX_ARGS 20u
#define KOSH_COMMAND_MAX_NAME 63u
#define KOSH_COMMAND_MAX_HELP 255u

typedef struct kosh_context kosh_context_t;
typedef void (*kosh_output_t)(void *data, const char *text, size_t length);
typedef int (*kosh_command_t)(kosh_context_t *context, int argc,
                             const char *const argv[], void *data);

/* No worker or subsystem initialization. Empty registry; output is required.
   Operations on a context must be serialized by the application, outside IRQ.
   Output data lives through context destruction. Command data is borrowed;
   retain it until unregister and any active callback have both completed.
   Output callbacks must not reenter operations on the same context. */
kosh_context_t *kosh_context_create(kosh_output_t output, void *data);
/* Refuses with EBUSY during execution/output, retaining all resources. */
int kosh_context_destroy(kosh_context_t *context);

/* Copies name/help; duplicate names fail with EEXIST. Command callbacks may
   register/unregister commands, including themselves. An active removed entry
   retires after its callback returns. Unregister does not destroy caller data. */
int kosh_command_register(kosh_context_t *context, const char *name,
                          const char *help, kosh_command_t command, void *data);
int kosh_command_unregister(kosh_context_t *context, const char *name);
/* Opt-in help/echo commands, installed together or neither on failure. */
int kosh_register_core_commands(kosh_context_t *context);
int kosh_command_help(kosh_context_t *context, const char *name);
int kosh_write(kosh_context_t *context, const char *text, size_t length);

/* Caller-driven synchronous dispatch. No parser/dispatch allocations.
   Supports whitespace-separated words, single/double quotes (including empty
   arguments), and backslash escapes outside single quotes. This is a console
   grammar: no expansion, pipelines, redirection or command chaining. Other
   characters are literal. argv[argc] is NULL; argv bytes live through return.
   Errors (syntax, bounds, unknown command, reentry) return -1 with errno.
   Otherwise returns the handler's nonnegative status; blank input returns 0.
   A handler may return -1 with errno for an application error. Recursive
   execute/destroy is EBUSY. Blocking handlers block the calling thread/carrier;
   the application chooses scheduling and must copy argv for asynchronous work. */
int kosh_execute_line(kosh_context_t *context, const char *line);
__END_DECLS
#endif

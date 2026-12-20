/* Private legacy-to-command-core adapter. */
#ifndef KOSH_COMMAND_INTERNAL_H
#define KOSH_COMMAND_INTERNAL_H
#include "include/command.h"
int kosh_command_register_legacy(kosh_context_t *, const char *, const char *,
                                 void (*)(int, char *[]));
int kosh_command_execute_argv(kosh_context_t *, int, char *[]);
/* Print ambiguous matches and return the longest common command prefix. */
unsigned kosh_complete(kosh_context_t *, const char *, char *);
#endif

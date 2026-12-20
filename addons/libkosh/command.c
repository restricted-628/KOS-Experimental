/* KallistiOS ##version##
   Caller-driven KOSh command contexts. Copyright (C) 2026 Joseph Black. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "command_internal.h"

typedef struct command_entry {
    struct command_entry *next;
    char *name, *help;
    kosh_command_t command;
    void (*legacy)(int, char *[]);
    void *data;
    int removed;
} command_entry_t;

struct kosh_context {
    command_entry_t *commands, *active;
    kosh_output_t output;
    void *data;
    int executing, writing;
};

static int usable(kosh_context_t *context) {
    if(!context) { errno = EINVAL; return -1; }
    if(context->writing) { errno = EBUSY; return -1; }
    return 0;
}

static command_entry_t *find(kosh_context_t *context, const char *name) {
    command_entry_t *entry;
    for(entry = context->commands; entry; entry = entry->next)
        if(!strcmp(entry->name, name)) return entry;
    return NULL;
}

kosh_context_t *kosh_context_create(kosh_output_t output, void *data) {
    kosh_context_t *context;
    if(!output) { errno = EINVAL; return NULL; }
    context = calloc(1, sizeof(*context));
    if(!context) { errno = ENOMEM; return NULL; }
    context->output = output;
    context->data = data;
    return context;
}

int kosh_context_destroy(kosh_context_t *context) {
    command_entry_t *entry, *next;
    if(usable(context) < 0) return -1;
    if(context->executing) { errno = EBUSY; return -1; }
    for(entry = context->commands; entry; entry = next) {
        next = entry->next;
        free(entry);
    }
    free(context);
    return 0;
}

static int register_command(kosh_context_t *context, const char *name,
                            const char *help, kosh_command_t command,
                            void (*legacy)(int, char *[]), void *data) {
    command_entry_t *entry;
    size_t namesize, helpsize, i;
    if(usable(context) < 0) return -1;
    if(!name || !help || (!command && !legacy)) { errno = EINVAL; return -1; }
    namesize = strnlen(name, KOSH_COMMAND_MAX_NAME + 1);
    helpsize = strnlen(help, KOSH_COMMAND_MAX_HELP + 1);
    if(namesize > KOSH_COMMAND_MAX_NAME || helpsize > KOSH_COMMAND_MAX_HELP) {
        errno = E2BIG; return -1;
    }
    if(!namesize) { errno = EINVAL; return -1; }
    for(i = 0; i < namesize; ++i) {
        unsigned char ch = (unsigned char)name[i];
        if(ch < 33 || ch > 126 || ch == '\'' || ch == '"' || ch == '\\') {
            errno = EINVAL; return -1;
        }
    }
    if(find(context, name)) { errno = EEXIST; return -1; }
    entry = calloc(1, sizeof(*entry) + namesize + helpsize + 2);
    if(!entry) { errno = ENOMEM; return -1; }
    entry->name = (char *)(entry + 1);
    entry->help = entry->name + namesize + 1;
    memcpy(entry->name, name, namesize + 1);
    memcpy(entry->help, help, helpsize + 1);
    entry->command = command;
    entry->legacy = legacy;
    entry->data = data;
    entry->next = context->commands;
    context->commands = entry;
    return 0;
}

int kosh_command_register(kosh_context_t *context, const char *name,
                          const char *help, kosh_command_t command, void *data) {
    return register_command(context, name, help, command, NULL, data);
}

int kosh_command_register_legacy(kosh_context_t *context, const char *name,
                                 const char *help, void (*command)(int, char *[])) {
    return register_command(context, name, help, NULL, command, NULL);
}

int kosh_command_unregister(kosh_context_t *context, const char *name) {
    command_entry_t **slot, *entry;
    if(usable(context) < 0) return -1;
    if(!name) { errno = EINVAL; return -1; }
    for(slot = &context->commands; (entry = *slot); slot = &entry->next) {
        if(strcmp(entry->name, name)) continue;
        *slot = entry->next;
        if(entry == context->active) entry->removed = 1;
        else free(entry);
        return 0;
    }
    errno = ENOENT;
    return -1;
}

int kosh_write(kosh_context_t *context, const char *text, size_t length) {
    if(usable(context) < 0) return -1;
    if(!text && length) { errno = EINVAL; return -1; }
    if(!length) return 0;
    context->writing = 1;
    context->output(context->data, text, length);
    context->writing = 0;
    return 0;
}

static void write_string(kosh_context_t *context, const char *text) {
    kosh_write(context, text, strlen(text));
}

int kosh_command_help(kosh_context_t *context, const char *name) {
    command_entry_t *entry;
    if(usable(context) < 0) return -1;
    if(name) {
        entry = find(context, name);
        if(!entry) { errno = ENOENT; return -1; }
        write_string(context, entry->name);
        write_string(context, " - ");
        write_string(context, entry->help);
        write_string(context, "\n");
        return 0;
    }
    write_string(context, "Commands:\n");
    for(entry = context->commands; entry; entry = entry->next) {
        write_string(context, "  ");
        write_string(context, entry->name);
        write_string(context, " - ");
        write_string(context, entry->help);
        write_string(context, "\n");
    }
    return 0;
}

static int core_help(kosh_context_t *context, int argc,
                     const char *const argv[], void *data) {
    (void)data;
    if(argc > 2) { errno = EINVAL; return -1; }
    return kosh_command_help(context, argc == 2 ? argv[1] : NULL);
}

static int core_echo(kosh_context_t *context, int argc,
                     const char *const argv[], void *data) {
    int i;
    (void)data;
    for(i = 1; i < argc; ++i) {
        if(i > 1) write_string(context, " ");
        write_string(context, argv[i]);
    }
    write_string(context, "\n");
    return 0;
}

int kosh_register_core_commands(kosh_context_t *context) {
    if(usable(context) < 0) return -1;
    if(find(context, "help") || find(context, "echo")) { errno = EEXIST; return -1; }
    if(kosh_command_register(context, "help", "help [command]", core_help, NULL) < 0)
        return -1;
    if(kosh_command_register(context, "echo", "echo [words...]", core_echo, NULL) < 0) {
        int error = errno;
        kosh_command_unregister(context, "help");
        errno = error;
        return -1;
    }
    return 0;
}

int kosh_command_execute_argv(kosh_context_t *context, int argc, char *argv[]) {
    command_entry_t *entry;
    int result;
    if(usable(context) < 0) return -1;
    if(context->executing) { errno = EBUSY; return -1; }
    if(argc < 0 || argc > (int)KOSH_COMMAND_MAX_ARGS || (argc && !argv)) {
        errno = EINVAL; return -1;
    }
    if(!argc) return 0;
    entry = find(context, argv[0]);
    if(!entry) { errno = ENOENT; return -1; }
    context->executing = 1;
    context->active = entry;
    if(entry->command)
        result = entry->command(context, argc, (const char *const *)argv, entry->data);
    else { entry->legacy(argc, argv); result = 0; }
    context->active = NULL;
    context->executing = 0;
    if(entry->removed) free(entry);
    return result;
}

static int space(unsigned char ch) {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

int kosh_execute_line(kosh_context_t *context, const char *line) {
    char words[KOSH_COMMAND_MAX_LINE + 1], *argv[KOSH_COMMAND_MAX_ARGS + 1];
    size_t read = 0, written = 0, length;
    int argc = 0;
    if(usable(context) < 0) return -1;
    if(context->executing) { errno = EBUSY; return -1; }
    if(!line) { errno = EINVAL; return -1; }
    length = strnlen(line, KOSH_COMMAND_MAX_LINE + 1);
    if(length > KOSH_COMMAND_MAX_LINE) { errno = E2BIG; return -1; }
    while(read < length) {
        char quote = 0;
        while(read < length && space((unsigned char)line[read])) ++read;
        if(read == length) break;
        if(argc == (int)KOSH_COMMAND_MAX_ARGS) { errno = E2BIG; return -1; }
        argv[argc++] = words + written;
        while(read < length) {
            char ch = line[read++];
            if(!quote && space((unsigned char)ch)) break;
            if(ch == '\\' && quote != '\'') {
                if(read == length) { errno = EINVAL; return -1; }
                words[written++] = line[read++];
            }
            else if(ch == '\'' || ch == '"') {
                if(!quote) quote = ch;
                else if(quote == ch) quote = 0;
                else words[written++] = ch;
            }
            else words[written++] = ch;
        }
        if(quote) { errno = EINVAL; return -1; }
        words[written++] = '\0';
    }
    argv[argc] = NULL;
    return kosh_command_execute_argv(context, argc, argv);
}

unsigned kosh_complete(kosh_context_t *context, const char *prefix, char *result) {
    size_t n = strlen(prefix);
    unsigned matches = 0;
    if(usable(context) < 0) return 0;
    for(command_entry_t *e = context->commands; e; e = e->next) {
        if(strncmp(e->name, prefix, n)) continue;
        if(++matches == 1) strcpy(result, e->name);
        else {
            size_t end = n;
            while(result[end] && result[end] == e->name[end]) ++end;
            result[end] = 0;
        }
    }
    if(matches > 1) {
        for(command_entry_t *e = context->commands; e; e = e->next) {
            if(strncmp(e->name, prefix, n)) continue;
            write_string(context, e->name);
            write_string(context, "  ");
        }
        write_string(context, "\n");
    }
    return matches;
}

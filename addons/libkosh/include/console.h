/* KallistiOS: application-driven KOSH dropdown. */
#ifndef KOSH_CONSOLE_H
#define KOSH_CONSOLE_H
#include <conio/canvas.h>
#include <kosh/command.h>
__BEGIN_DECLS

typedef struct kosh_console kosh_console_t;

/* A private registry with help, echo, clear and close. No worker, filesystem
   commands, scene ownership or global I/O changes. One application thread. */
kosh_console_t *kosh_console_create(unsigned columns, unsigned rows);
int kosh_console_destroy(kosh_console_t *console);
/* Borrowed for registration and dispatch. Never destroy this context directly. */
kosh_context_t *kosh_console_context(kosh_console_t *console);
void kosh_console_show(kosh_console_t *console, bool open);
bool kosh_console_open(const kosh_console_t *console);
/* True when consumed, including the toggle key. Closing releases focus
   immediately. Advance once per update with elapsed milliseconds. */
bool kosh_console_key(kosh_console_t *console, int key);
void kosh_console_update(kosh_console_t *console, unsigned elapsed_ms);
void kosh_console_draw(const kosh_console_t *console, conio_canvas_t *canvas);
/* Echo a command, save history and report dispatch errors to the console.
   Use kosh_execute_line() directly for silent programmatic dispatch. */
int kosh_console_run(kosh_console_t *console, const char *line);
/* Optional line receiver for application-provided serial/tool input.
   Zero-initialize one per stream. Feed on the game thread. CR, LF and
   CRLF terminate lines. Invalid or overlong lines are discarded in full.
   Returns the number of commands run, or -1 on any error in the batch. */
typedef struct kosh_receiver {
    char line[KOSH_COMMAND_MAX_LINE+1];
    unsigned used;
    int discard;
} kosh_receiver_t;
int kosh_console_feed(kosh_console_t *console, kosh_receiver_t *receiver,
                      const char *bytes, size_t length);

/* Byte sink for conio_output_bind(). Pass the console as data and
   explicitly unbind before destroying it. */
void kosh_console_output(void *data, const char *text, size_t length);
int kosh_console_printf(kosh_console_t *console, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

__END_DECLS
#endif

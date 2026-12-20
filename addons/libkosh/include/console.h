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

/* Optional game-thread SCIF bridge. Supply exclusive, caller-owned storage
   until detached with NULL. Attaching resets the queue and line receiver.
   Configure the port separately. Duplex dispatches trusted commands only.
   Never free the bridge or console inside a command callback. */
typedef struct kosh_serial {
    kosh_receiver_t input;
    unsigned char tx[1024];
    unsigned head, used, dropped;
    bool duplex, sampled;
    uint32_t sequence;
} kosh_serial_t;

void kosh_serial_attach(kosh_console_t *console, kosh_serial_t *bridge, bool duplex);
kosh_serial_t *kosh_serial_attached(kosh_console_t *console);
/* Attempt at most 32 bytes each way. Returns command count or -1 on error.
   A full transmit FIFO defers the remaining bytes to the next poll. */
int kosh_serial_poll(kosh_console_t *console);

/* Byte sink for conio_output_bind(). Pass the console as data and
   explicitly unbind before destroying it. */
void kosh_console_output(void *data, const char *text, size_t length);
int kosh_console_printf(kosh_console_t *console, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

__END_DECLS
#endif

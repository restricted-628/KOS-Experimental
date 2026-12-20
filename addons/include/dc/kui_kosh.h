/* KallistiOS: optional input and drawing policy for KUI with KOSH. */
#ifndef DC_KUI_KOSH_H
#define DC_KUI_KOSH_H

#include <dc/kui.h>
#include <kosh/console.h>

/* The application owns both objects. Opening the console releases any
   in-progress drag or button press, preserving window and keyboard focus. */
static inline void kui_kosh_show(kui_context_t *ui, kosh_console_t *shell, bool open) {
    if(open) kui_cancel(ui);
    kosh_console_show(shell, open);
}

static inline kui_event_t kui_kosh_key(kui_context_t *ui, kosh_console_t *shell,
                                       int key) {
    if(key >= 0 && !kosh_console_key(shell, key))
        return kui_key(ui, key);
    if(kosh_console_open(shell)) kui_cancel(ui);
    kui_event_t none = {KUI_NONE, NULL, NULL};
    return none;
}

/* Feed the held button every update, including while the console is open.
   A press begun in the console cannot become a new press in a window. */
static inline kui_event_t kui_kosh_pointer(kui_context_t *ui, kosh_console_t *shell,
                                           int x, int y, bool down, int wheel) {
    if(!kosh_console_open(shell))
        return kui_pointer(ui, x, y, down, wheel);
    kui_cancel(ui);
    ui->down = down;
    if(wheel)
        kosh_console_key(shell, wheel > 0 ? CONIO_KEY_PAGE_UP : CONIO_KEY_PAGE_DOWN);
    kui_event_t none = {KUI_NONE, NULL, NULL};
    return none;
}

/* Both draw into the same open Conio canvas. Keep drawing while closing. */
static inline void kui_kosh_draw(const kui_context_t *ui, const kosh_console_t *shell,
                                 conio_canvas_t *canvas) {
    kui_draw(ui, canvas);
    kosh_console_draw(shell, canvas);
}
#endif

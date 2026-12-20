/* KallistiOS: application-owned modal forms and scrolling text. */
#ifndef DC_KUI_DIALOG_H
#define DC_KUI_DIALOG_H
#include <dc/kui.h>
#include <stddef.h>
__BEGIN_DECLS

#define KUI_DIALOG_ROWS 8
typedef struct kui_property {
    const char *name;
    int value, min, max, step;
} kui_property_t;

typedef struct kui_dialog {
    kui_window_t window;
    kui_control_t controls[2*KUI_DIALOG_ROWS+3];
    char values[KUI_DIALOG_ROWS][12];
    unsigned rows;
    bool color;
} kui_dialog_t;

typedef enum { KUI_PENDING, KUI_ACCEPTED, KUI_CANCELLED } kui_result_t;

/* Keep dialog storage and strings live until dismissal. Values are copied
   on open. Pass each dispatched event to kui_dialog_event and read results
   only on acceptance. A dialog can be reused after it closes. */
int kui_confirm(kui_context_t *ui, kui_dialog_t *dialog, const char *title,
                const char *message, const char *accept, const char *cancel);
int kui_properties(kui_context_t *ui, kui_dialog_t *dialog, const char *title,
                   const kui_property_t *properties, unsigned count);
int kui_color_picker(kui_context_t *ui, kui_dialog_t *dialog, const char *title,
                     uint32_t argb);
kui_result_t kui_dialog_event(kui_context_t *ui, kui_dialog_t *dialog, kui_event_t event);
int kui_dialog_value(const kui_dialog_t *dialog, unsigned row);
uint32_t kui_dialog_color(const kui_dialog_t *dialog);

#define KUI_LOG_ROWS 64
#define KUI_LOG_COLS 80
typedef struct kui_log {
    kui_control_t view;
    const char *lines[KUI_LOG_ROWS];
    char storage[KUI_LOG_ROWS][KUI_LOG_COLS+1];
    unsigned column, columns;
} kui_log_t;

/* Attach &log.view directly as a window's control. Do not move the log. */
int kui_log_init(kui_log_t *log, conio_rect_t rect);
void kui_log_write(void *log, const char *text, size_t length);
int kui_log_printf(kui_log_t *log, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

__END_DECLS
#endif

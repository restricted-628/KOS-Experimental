/* KallistiOS: modal forms and rolling logs. */
#include <dc/kui_dialog.h>
#include "layout.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int begin(kui_context_t *ui, kui_dialog_t *d, const char *title,
                 unsigned count, int height) {
    if(!ui || !d || !title || ui->width < 320 || ui->height < height) {
        errno = EINVAL;
        return -1;
    }
    for(unsigned i = 0; i < ui->count; ++i)
        if(ui->stack[i] == &d->window) {
            errno = EBUSY;
            return -1;
        }

    *d = (kui_dialog_t){0};
    d->window = (kui_window_t){
        .title=title, .rect={(ui->width-320)/2, (ui->height-height)/2, 320, height},
        .modal=true, .closable=true, .controls=d->controls, .count=count
    };
    int y = height-KUI_TITLE_HEIGHT-36;
    d->controls[count-2] = (kui_control_t){KUI_BUTTON, {12,y,142,26}, .text="Apply"};
    d->controls[count-1] = (kui_control_t){KUI_BUTTON, {166,y,142,26}, .text="Cancel"};
    return 0;
}

int kui_confirm(kui_context_t *ui, kui_dialog_t *d, const char *title,
                const char *message, const char *accept, const char *cancel) {
    if(begin(ui, d, title, 3, 112)) return -1;
    d->controls[0] = (kui_control_t){KUI_LABEL, {12,12,296,22}, .text=message};
    d->controls[1].text = accept ? accept : "OK";
    if(cancel) d->controls[2].text = cancel;
    return kui_show(ui, &d->window);
}

int kui_dialog_value(const kui_dialog_t *d, unsigned row) {
    return row < d->rows ? d->controls[2*row+1].value : 0;
}

uint32_t kui_dialog_color(const kui_dialog_t *d) {
    uint32_t argb = 0;
    for(unsigned i = 0; i < 4; ++i)
        argb |= (uint32_t)kui_dialog_value(d, i) << (24-8*i);
    return argb;
}

static void refresh(kui_dialog_t *d) {
    if(!d->color) return;
    d->controls[8].color = kui_dialog_color(d);
    const char *channels = "ARGB";
    for(unsigned i = 0; i < 4; ++i)
        snprintf(d->values[i], sizeof(d->values[i]), "%c %3d", channels[i],
                 kui_dialog_value(d, i));
}

int kui_color_picker(kui_context_t *ui, kui_dialog_t *d, const char *title,
                     uint32_t argb) {
    if(begin(ui, d, title, 11, 246)) return -1;
    d->rows = 4;
    d->color = true;
    for(int i = 0; i < 4; ++i) {
        int y = 10+30*i;
        d->controls[2*i] = (kui_control_t){KUI_LABEL, {12,y,56,22}, .text=d->values[i]};
        d->controls[2*i+1] = (kui_control_t){
            KUI_SLIDER, {70,y,238,22}, .max=255, .value=(argb >> (24-8*i)) & 255
        };
    }
    d->controls[8] = (kui_control_t){KUI_SWATCH, {12,134,296,34}, .disabled=true};
    refresh(d);
    return kui_show(ui, &d->window);
}

int kui_properties(kui_context_t *ui, kui_dialog_t *d, const char *title,
                   const kui_property_t *props, unsigned count) {
    if(!props || !count || count > KUI_DIALOG_ROWS) {
        errno = EINVAL;
        return -1;
    }
    if(begin(ui, d, title, count*2+2, 80+count*30)) return -1;
    d->rows = count;
    for(unsigned i = 0; i < count; ++i) {
        int y = 10+30*i;
        d->controls[2*i] = (kui_control_t){KUI_LABEL, {12,y,150,22}, .text=props[i].name};
        d->controls[2*i+1] = (kui_control_t){
            KUI_SPIN, {168,y,140,22}, .value=props[i].value, .min=props[i].min,
            .max=props[i].max, .step=props[i].step
        };
    }
    return kui_show(ui, &d->window);
}

kui_result_t kui_dialog_event(kui_context_t *ui, kui_dialog_t *d, kui_event_t e) {
    if(e.window != &d->window) return KUI_PENDING;
    if(e.action == KUI_CLOSED) return KUI_CANCELLED;
    if(e.action == KUI_CHANGE) refresh(d);
    if(e.action != KUI_ACTIVATE) return KUI_PENDING;
    kui_control_t *apply = &d->controls[d->window.count-2];
    if(e.control != apply && e.control != apply+1) return KUI_PENDING;
    kui_dismiss(ui, &d->window);
    return e.control == apply ? KUI_ACCEPTED : KUI_CANCELLED;
}

int kui_log_init(kui_log_t *log, conio_rect_t rect) {
    if(!log || rect.w < 24 || rect.h < KUI_ROW_HEIGHT) {
        errno = EINVAL;
        return -1;
    }
    *log = (kui_log_t){0};
    log->columns = clamp((rect.w-16)/8, 1, KUI_LOG_COLS);
    log->view = (kui_control_t){KUI_TEXT, rect, .items=log->lines, .count=1};
    for(int i = 0; i < KUI_LOG_ROWS; ++i)
        log->lines[i] = log->storage[i];
    return 0;
}

static void newline(kui_log_t *log) {
    kui_control_t *view = &log->view;
    bool follow = view->first+rows(view) >= view->count;
    if(view->count == KUI_LOG_ROWS) {
        const char *old = log->lines[0];
        memmove(log->lines, log->lines+1, sizeof(log->lines)-sizeof(old));
        log->lines[KUI_LOG_ROWS-1] = old;
        if(view->first) --view->first;
        if(view->value) --view->value;
    }
    else ++view->count;
    if(follow) {
        view->first = clamp(view->count-rows(view), 0, view->count);
        view->value = view->count-1;
    }
    log->column = 0;
    char *line = (char *)log->lines[view->count-1];
    line[0] = 0;
}

void kui_log_write(void *data, const char *text, size_t length) {
    kui_log_t *log = data;
    while(length--) {
        unsigned char ch = *text++;
        if(ch == '\n') newline(log);
        else if(ch == '\r') log->column = 0;
        else {
            if(log->column == log->columns) newline(log);
            char *line = (char *)log->lines[log->view.count-1];
            line[log->column++] = ch >= 32 && ch <= 126 ? ch : ' ';
            line[log->column] = 0;
        }
    }
}

int kui_log_printf(kui_log_t *log, const char *format, ...) {
    char buffer[512];
    va_list args;
    va_start(args, format);
    int n = vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    if(n > 0) kui_log_write(log, buffer, (size_t)n < sizeof(buffer) ? (size_t)n : sizeof(buffer)-1);
    return n;
}

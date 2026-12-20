/* KallistiOS: an in-game KOSH console. */
#include "console.h"
#include "command_internal.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LINES = 96, COLS = 96, HISTORY = 16, SLIDE_MS = 180 };
struct kosh_console {
    kosh_context_t *context;
    kosh_serial_t *serial;
    unsigned cols, rows, head, used, column, scroll;
    unsigned next, count, recalled, slide, blink;
    bool open, running;
    conio_edit_t input, draft;
    char history[HISTORY][KOSH_COMMAND_MAX_LINE + 1];
    char log[LINES][COLS + 1];
};

static unsigned limit(const kosh_console_t *c) {
    unsigned used = c->used - (c->column == 0);
    return used > c->rows ? used - c->rows : 0;
}

static void advance(kosh_console_t *c) {
    c->head = (c->head+1) % LINES;
    c->column = 0;
    c->log[c->head][0] = 0;
    if(c->used < LINES) ++c->used;
    if(c->scroll && c->scroll < limit(c)) ++c->scroll;
}

void kosh_serial_attach(kosh_console_t *c, kosh_serial_t *bridge, bool duplex) {
    if(bridge) *bridge = (kosh_serial_t){.duplex=duplex};
    c->serial = bridge;
}

kosh_serial_t *kosh_serial_attached(kosh_console_t *c) {
    return c->serial;
}

void kosh_console_output(void *data, const char *s, size_t n) {
    kosh_console_t *c = data;
    while(n--) {
        unsigned char ch = *s++;
        kosh_serial_t *b = c->serial;
        if(b) {
            if(b->used == sizeof(b->tx)) ++b->dropped;
            else {
                b->tx[(b->head+b->used)%sizeof(b->tx)] = ch;
                ++b->used;
            }
        }
        if(ch == '\n') advance(c);
        else if(ch == '\r') c->column = 0;
        else {
            if(c->column == c->cols) advance(c);
            c->log[c->head][c->column++] = ch == '\t' ? ' ' :
                (ch >= 32 && ch <= 126 ? ch : '?');
            c->log[c->head][c->column] = 0;
        }
    }
}

int kosh_console_printf(kosh_console_t *c, const char *fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if(n > 0) kosh_console_output(c, buf, (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf)-1);
    return n;
}

static int panel_command(kosh_context_t *ctx, int argc, const char *const argv[], void *data) {
    (void)ctx;
    kosh_console_t *c = data;
    if(argc != 1) { errno = EINVAL; return -1; }
    if(!strcmp(argv[0], "close")) kosh_console_show(c, false);
    else if(!strcmp(argv[0], "history")) {
        for(unsigned i = c->count; i; --i)
            kosh_console_printf(c, "%s\n", c->history[(c->next+HISTORY-i)%HISTORY]);
    }
    else {
        c->head = c->column = c->scroll = 0;
        c->used = 1;
        c->log[0][0] = 0;
    }
    return 0;
}

kosh_console_t *kosh_console_create(unsigned cols, unsigned rows) {
    if(cols < 12 || cols > COLS || !rows || rows > 32) { errno = EINVAL; return NULL; }
    kosh_console_t *c = calloc(1, sizeof(*c));
    if(!c) return NULL;
    c->cols = cols;
    c->rows = rows;
    c->used = 1;
    c->context = kosh_context_create(kosh_console_output, c);
    if(!c->context || kosh_register_core_commands(c->context) < 0 ||
       kosh_command_register(c->context, "clear", "Clear scrollback", panel_command, c) < 0 ||
       kosh_command_register(c->context, "history", "Show recent commands", panel_command, c) < 0 ||
       kosh_command_register(c->context, "close", "Hide console", panel_command, c) < 0) {
        int error = errno;
        if(c->context) kosh_context_destroy(c->context);
        free(c);
        errno = error;
        return NULL;
    }
    return c;
}

int kosh_console_destroy(kosh_console_t *c) {
    if(!c) { errno = EINVAL; return -1; }
    if(kosh_context_destroy(c->context) < 0) return -1;
    free(c);
    return 0;
}

kosh_context_t *kosh_console_context(kosh_console_t *c) { return c->context; }
void kosh_console_show(kosh_console_t *c, bool open) { c->open = open; c->blink = 0; }
bool kosh_console_open(const kosh_console_t *c) { return c->open; }

int kosh_console_run(kosh_console_t *c, const char *line) {
    if(!line) { errno = EINVAL; return -1; }
    if(c->running) { errno = EBUSY; return -1; }
    if(strnlen(line, KOSH_COMMAND_MAX_LINE+1) > KOSH_COMMAND_MAX_LINE) {
        errno = E2BIG;
        return -1;
    }
    c->scroll = c->recalled = 0;
    if(!*line) return 0;
    if(!c->count || strcmp(c->history[(c->next+HISTORY-1)%HISTORY], line)) {
        strcpy(c->history[c->next], line);
        c->next = (c->next+1) % HISTORY;
        if(c->count < HISTORY) ++c->count;
    }
    kosh_console_printf(c, "%s> %s\n", c->column ? "\n" : "", line);
    c->running = true;
    int rc = kosh_execute_line(c->context, line);
    c->running = false;
    if(rc < 0) {
        int error = errno;
        kosh_console_printf(c, "%s\n", error == ENOENT ? "Unknown command. Try help." :
                            strerror(error));
        errno = error;
    }
    return rc;
}

int kosh_console_feed(kosh_console_t *c, kosh_receiver_t *rx,
                      const char *bytes, size_t length) {
    if(!c || !rx || (!bytes && length)) { errno = EINVAL; return -1; }
    if(c->running) { errno = EBUSY; return -1; }
    int error = 0, executed = 0;
    while(length--) {
        unsigned char ch = *bytes++;
        if(ch == '\r' || ch == '\n') {
            if(rx->discard) error = rx->discard;
            else if(rx->used) {
                rx->line[rx->used] = 0;
                if(kosh_console_run(c, rx->line) < 0) error = errno;
                else ++executed;
            }
            rx->used = rx->discard = 0;
        }
        else if(!rx->discard) {
            if(ch == 8 || ch == 127) {
                if(rx->used) --rx->used;
            }
            else if((ch < 32 && ch != '\t') || ch > 126) rx->discard = EINVAL;
            else if(rx->used == KOSH_COMMAND_MAX_LINE) rx->discard = E2BIG;
            else rx->line[rx->used++] = ch;
        }
    }
    if(error) { errno = error; return -1; }
    return executed;
}

bool kosh_console_key(kosh_console_t *c, int key) {
    if(key == '~' || key == '\x60' || key == CONIO_KEY_GRAVE) {
        kosh_console_show(c, !c->open);
        return true;
    }
    if(!c->open || key < 0) return false;
    if(c->running) return true;
    c->blink = 0;
    switch(key) {
        case CONIO_KEY_ESCAPE: kosh_console_show(c, false); break;
        case CONIO_KEY_ENTER:
        case '\n':
            kosh_console_run(c, c->input.text);
            conio_edit_set(&c->input, "");
            break;
        case CONIO_KEY_UP:
        case CONIO_KEY_DOWN:
            if(key == CONIO_KEY_UP) {
                if(c->recalled == c->count) break;
                if(!c->recalled) c->draft = c->input;
                ++c->recalled;
            }
            else if(c->recalled) --c->recalled;
            else break;
            if(c->recalled)
                conio_edit_set(&c->input, c->history[(c->next+HISTORY-c->recalled)%HISTORY]);
            else c->input = c->draft;
            break;
        case CONIO_KEY_PAGE_UP:
            c->scroll += c->rows;
            if(c->scroll > limit(c)) c->scroll = limit(c);
            break;
        case CONIO_KEY_PAGE_DOWN:
            c->scroll = c->scroll > c->rows ? c->scroll-c->rows : 0;
            break;
        case CONIO_KEY_TAB: {
            char match[KOSH_COMMAND_MAX_NAME+1];
            if(strchr(c->input.text, ' ')) break;
            c->scroll = 0;
            unsigned n = kosh_complete(c->context, c->input.text, match);
            if(n) conio_edit_set(&c->input, match);
            if(n == 1) conio_edit_key(&c->input, ' ');
            break;
        }
        default: conio_edit_key(&c->input, key);
    }
    return true;
}

void kosh_console_update(kosh_console_t *c, unsigned ms) {
    c->blink = (c->blink + ms%1000) % 1000;
    if(c->open) c->slide = ms >= SLIDE_MS-c->slide ? SLIDE_MS : c->slide+ms;
    else c->slide = ms >= c->slide ? 0 : c->slide-ms;
}

void kosh_console_draw(const kosh_console_t *c, conio_canvas_t *canvas) {
    if(!c->slide) return;
    int w = conio_canvas_bounds(canvas).w;
    int h = c->rows*16 + 60;
    int x = (w - (int)c->cols*8)/2;
    int t = c->slide;
    int y = h * (t*t*(3*SLIDE_MS-2*t) / SLIDE_MS) / (SLIDE_MS*SLIDE_MS) - h;
    uint32_t accent = 0xffffae55;
    conio_box(canvas, (conio_rect_t){0,y,w,h}, 0xf20b1420);
    conio_gradient(canvas, (conio_rect_t){0,y,w,24}, 0xff374a60, 0xff223246);
    conio_box(canvas, (conio_rect_t){0,y,4,24}, accent);
    conio_text(canvas, x, y+4, accent, "KOSH", 4);
    if(w >= 360)
        conio_text(canvas, w-x-224, y+4, 0xffb5c7da,
                   c->scroll ? "SCROLLBACK   PGDN to return" : "TAB complete   ESC dismiss", 28);
    unsigned skip = c->scroll + (c->column == 0);
    for(unsigned i = 0; i < c->rows && i+skip < c->used; ++i) {
        unsigned j = (c->head+LINES-i-skip) % LINES;
        const char *line = c->log[j];
        conio_text(canvas, x, y+h-48-(int)i*16, line[0] == '>' ? accent : 0xffdae4f0,
                   line, c->cols);
    }
    conio_box(canvas, (conio_rect_t){0,y+h-29,w,1}, 0xff415972);
    conio_gradient(canvas, (conio_rect_t){0,y+h-28,w,26}, 0xff1e3043, 0xff162333);
    conio_icon(canvas, x, y+h-23, accent, CONIO_ICON_PROMPT);
    conio_edit_draw(canvas, x+16, y+h-23, 0xffffffff, &c->input, c->cols-2, c->blink < 550);
    conio_box(canvas, (conio_rect_t){0,y+h-2,w,2}, accent);
}

/* KallistiOS: the editor used by both the shell and GUI text fields. */
#include "canvas.h"
#include <string.h>

void conio_edit_set(conio_edit_t *e, const char *text) {
    e->cursor = strnlen(text, sizeof(e->text) - 1);
    memmove(e->text, text, e->cursor);
    e->text[e->cursor] = 0;
}

bool conio_edit_key(conio_edit_t *e, int key) {
    unsigned n = strlen(e->text);
    switch(key) {
        case CONIO_KEY_LEFT: if(e->cursor) --e->cursor; break;
        case CONIO_KEY_RIGHT: if(e->cursor < n) ++e->cursor; break;
        case CONIO_KEY_HOME: e->cursor = 0; break;
        case CONIO_KEY_END: e->cursor = n; break;
        case CONIO_KEY_BACKSPACE:
            if(!e->cursor) break;
            --e->cursor;
            /* fall through */
        case CONIO_KEY_DELETE:
        case 127:
            if(e->cursor < n)
                memmove(e->text + e->cursor, e->text + e->cursor + 1, n - e->cursor);
            break;
        default:
            if(key < 32 || key > 126) return false;
            if(n + 1 < sizeof(e->text)) {
                memmove(e->text + e->cursor + 1, e->text + e->cursor, n - e->cursor + 1);
                e->text[e->cursor++] = key;
            }
    }
    return true;
}

void conio_edit_draw(conio_canvas_t *c, int x, int y, uint32_t color,
                     const conio_edit_t *e, int cols, bool caret) {
    if(cols < 1) return;
    int first = (int)e->cursor >= cols ? (int)e->cursor - cols + 1 : 0;
    conio_text(c, x, y, color, e->text + first, cols);
    if(caret)
        conio_box(c, (conio_rect_t){x + 8*((int)e->cursor-first), y+1, 2, 14}, color);
}

/* KallistiOS: retained windows, input capture and actions. */
#include "layout.h"
#include <errno.h>
#include <string.h>

static int fail(int error) {
    errno = error;
    return -1;
}

int kui_init(kui_context_t *ui, int width, int height) {
    if(!ui || width < 160 || height < 96 || width > 4096 || height > 4096)
        return fail(EINVAL);
    *ui = (kui_context_t){.width=width, .height=height, .x=width/2, .y=height/2};
    return 0;
}

kui_window_t *kui_front(const kui_context_t *ui) {
    return ui->count ? ui->stack[ui->count-1] : NULL;
}

kui_window_t *kui_window_at(const kui_context_t *ui, int x, int y) {
    for(unsigned i = ui->count; i; --i) {
        kui_window_t *w = ui->stack[i-1];
        if(inside(visible(w), x, y)) return w;
        if(w->modal) break;
    }
    return NULL;
}

conio_rect_t kui_client(const kui_window_t *w) {
    conio_rect_t r = visible(w);
    r.y += KUI_TITLE_HEIGHT;
    r.h -= KUI_TITLE_HEIGHT;
    return r;
}

void kui_cancel(kui_context_t *ui) {
    ui->capture = NULL;
    ui->pressed = NULL;
    ui->dragging = ui->closing = ui->scrolling = ui->resizing = false;
    ui->title_button = 0;
}

static void unstack(kui_context_t *ui, kui_window_t *w, bool restore) {
    for(unsigned i = 0; i < ui->count; ++i) {
        if(ui->stack[i] != w) continue;
        if(ui->capture == w) kui_cancel(ui);
        if(restore && w->state != KUI_NORMAL) {
            w->rect = w->restore;
            w->state = KUI_NORMAL;
        }
        for(++i; i < ui->count; ++i) ui->stack[i-1] = ui->stack[i];
        ui->stack[--ui->count] = NULL;
        return;
    }
}

void kui_dismiss(kui_context_t *ui, kui_window_t *w) {
    unstack(ui, w, true);
}

kui_window_t *kui_find(const kui_context_t *ui, const char *title) {
    for(unsigned i = ui->count; i; --i)
        if(!strcmp(ui->stack[i-1]->title, title)) return ui->stack[i-1];
    return NULL;
}

int kui_window_state(kui_context_t *ui, kui_window_t *w, kui_window_state_t state) {
    if(!w || !w->resizable || (unsigned)state > KUI_MAXIMIZED) return fail(EINVAL);
    unsigned i = 0;
    while(i < ui->count && ui->stack[i] != w) ++i;
    if(i == ui->count) return fail(ENOENT);
    if(w->state == state) return 0;
    if(ui->capture == w) kui_cancel(ui);
    if(w->state == KUI_NORMAL) w->restore = w->rect;
    w->rect = state == KUI_MAXIMIZED ?
        (conio_rect_t){0, 0, ui->width, ui->height} : w->restore;
    w->state = state;
    return 0;
}

static void focus_next(kui_window_t *w, int step) {
    int i = w->focus ? (int)(w->focus-w->controls) : (step > 0 ? -1 : 0);
    w->focus = NULL;
    for(int n = (int)w->count; n; --n) {
        i += step;
        if(i < 0) i = w->count-1;
        if(i == (int)w->count) i = 0;
        if(interactive(&w->controls[i])) {
            w->focus = &w->controls[i];
            break;
        }
    }
}

static bool valid(const kui_control_t *c, int width, int height) {
    conio_rect_t r = c->rect;
    if((unsigned)c->kind > KUI_PLOT || r.x < 0 || r.y < 0 ||
       r.w > width-r.x || r.h > height-r.y) return false;
    if(c->kind == KUI_IMAGE) return r.w > 0 && r.h > 0 && (c->hidden || c->image);
    if(c->kind == KUI_LABEL && c->font == KUI_FONT_LARGE && r.h < 24) return false;
    if(r.w < 16 || r.h < 16) return false;
    if(c->kind == KUI_PLOT) return c->plot != NULL;
    if(c->kind == KUI_CHECK && r.w < 22) return false;
    if(list(c))
        return rows(c) && c->items && c->count > 0 && c->count <= 32767 &&
            c->value >= 0 && c->value < c->count &&
            c->first >= 0 && c->first <= clamp(c->count-rows(c), 0, c->count);
    if(c->kind == KUI_EDIT) return c->edit && r.w >= 24;
    if(c->kind == KUI_SLIDER || c->kind == KUI_SPIN || c->kind == KUI_PROGRESS ||
       c->kind == KUI_SCROLL)
        return c->step >= 0 && c->step <= 65535 && c->page >= 0 && c->page <= 65535 &&
            c->min >= -32768 && c->max <= 32767 && c->min < c->max &&
            c->value >= c->min && c->value <= c->max && (r.w >= 48 || (c->kind == KUI_SCROLL && r.h >= 48));
    return true;
}

int kui_show(kui_context_t *ui, kui_window_t *w) {
    if(!ui || !w || !w->title || w->rect.w < 64 || w->rect.w > ui->width ||
       w->rect.h < KUI_TITLE_HEIGHT || w->rect.h > ui->height ||
       (w->resizable && (w->rect.w < 116 || w->rect.h < KUI_TITLE_HEIGHT+12)) ||
       w->count > 256 || (w->count && !w->controls)) return fail(EINVAL);
    kui_window_t *front = kui_front(ui);
    if(front && front != w && front->modal && !w->modal) return fail(EBUSY);
    bool present = false;
    for(unsigned i = 0; i < ui->count; ++i)
        if(ui->stack[i] == w) present = true;
    if(!present && ui->count == KUI_MAX_WINDOWS) return fail(ENOSPC);
    if(present && front != w && front->modal) return fail(EBUSY);
    for(unsigned i = 0; i < w->count; ++i)
        if(!valid(&w->controls[i], w->rect.w, w->rect.h-KUI_TITLE_HEIGHT))
            return fail(EINVAL);
    kui_cancel(ui);
    if(present) unstack(ui, w, false);
    else {
        w->focus = NULL;
        focus_next(w, 1);
    }
    w->rect.x = clamp(w->rect.x, 0, ui->width-w->rect.w);
    w->rect.y = clamp(w->rect.y, 0, ui->height-w->rect.h);
    ui->stack[ui->count++] = w;
    return 0;
}

static kui_event_t close_window(kui_context_t *ui, kui_window_t *w) {
    kui_dismiss(ui, w);
    return (kui_event_t){KUI_CLOSED, w, NULL};
}

static kui_event_t change(kui_window_t *w, kui_control_t *c, int value) {
    if(list(c)) {
        value = clamp(value, 0, c->count-1);
        if(value < c->first) c->first = value;
        if(value >= c->first+rows(c)) c->first = value-rows(c)+1;
    }
    else if(c->kind != KUI_CHECK) value = clamp(value, c->min, c->max);
    if(c->value == value) return (kui_event_t){0};
    c->value = value;
    return (kui_event_t){KUI_CHANGE, w, c};
}

static kui_event_t activate(kui_window_t *w, kui_control_t *c) {
    if(c->kind == KUI_CHECK) return change(w, c, !c->value);
    return (kui_event_t){KUI_ACTIVATE, w, c};
}

kui_event_t kui_key(kui_context_t *ui, int key) {
    kui_window_t *w = kui_front(ui);
    if(!w || ui->capture) return (kui_event_t){0};
    if(key == CONIO_KEY_F6 && ui->count > 1 && !w->modal) {
        kui_show(ui, ui->stack[0]);
        return (kui_event_t){0};
    }
    if(key == CONIO_KEY_ESCAPE && w->closable) return close_window(ui, w);
    kui_control_t *c = w->focus;
    if(w->state == KUI_MINIMIZED) {
        if(key != CONIO_KEY_ENTER) return (kui_event_t){0};
        kui_window_state(ui, w, KUI_NORMAL);
        return (kui_event_t){KUI_RESIZED, w, NULL};
    }
    if(key == CONIO_KEY_TAB || key == CONIO_KEY_BACK_TAB || !c || !interactive(c)) {
        focus_next(w, key == CONIO_KEY_BACK_TAB ? -1 : 1);
        return (kui_event_t){0};
    }
    if(key == CONIO_KEY_ENTER || key == '\n') return activate(w, c);
    if(c->kind == KUI_EDIT) {
        size_t length = strlen(c->edit->text);
        if(conio_edit_key(c->edit, key)) {
            if(strlen(c->edit->text) != length)
                return (kui_event_t){KUI_CHANGE, w, c};
            return (kui_event_t){0};
        }
    }
    if(key == ' ') return activate(w, c);
    int step = (key == CONIO_KEY_DOWN || key == CONIO_KEY_RIGHT) -
               (key == CONIO_KEY_UP || key == CONIO_KEY_LEFT);
    if(list(c)) {
        if(key == CONIO_KEY_PAGE_UP) step = -rows(c);
        if(key == CONIO_KEY_PAGE_DOWN) step = rows(c);
        if(key == CONIO_KEY_HOME) return change(w, c, 0);
        if(key == CONIO_KEY_END) return change(w, c, c->count-1);
        if(step) return change(w, c, c->value+step);
    }
    if(c->kind == KUI_SLIDER || c->kind == KUI_SPIN || c->kind == KUI_SCROLL) {
        int page = c->page ? c->page : 10;
        if(key == CONIO_KEY_HOME) return change(w, c, c->min);
        if(key == CONIO_KEY_END) return change(w, c, c->max);
        if(key == CONIO_KEY_PAGE_UP) return change(w, c, c->value-page);
        if(key == CONIO_KEY_PAGE_DOWN) return change(w, c, c->value+page);
        if(step && (c->kind == KUI_SCROLL || key == CONIO_KEY_LEFT || key == CONIO_KEY_RIGHT))
            return change(w, c, c->value+step*(c->step ? c->step : 1));
    }
    if(step) focus_next(w, step);
    return (kui_event_t){0};
}

static kui_control_t *hit(kui_window_t *w, int x, int y) {
    for(unsigned i = w->count; i; --i) {
        kui_control_t *c = &w->controls[i-1];
        if(!c->hidden && inside(area(w, c), x, y)) return interactive(c) ? c : NULL;
    }
    return NULL;
}

kui_event_t kui_pointer(kui_context_t *ui, int x, int y, bool down, int wheel) {
    kui_event_t none = {0};
    bool start = down && !ui->down;
    ui->down = down;
    ui->pointer_visible = true;
    ui->x = x = clamp(x, 0, ui->width-1);
    ui->y = y = clamp(y, 0, ui->height-1);
    kui_window_t *w = ui->capture;
    if(!w) {
        if(!start && !wheel) return none;
        w = kui_window_at(ui, x, y);
        if(!w) return none;
        kui_control_t *c = w->state == KUI_MINIMIZED ? NULL : hit(w, x, y);
        if(!start) {
            if(c && (c->kind == KUI_SCROLL || c->kind == KUI_SLIDER || c->kind == KUI_SPIN))
                return change(w, c, c->value+(wheel > 0 ? -1 : 1)*(c->step ? c->step : 1));
            if(c && list(c))
                c->first = clamp(c->first-(wheel > 0 ? 1 : -1), 0,
                                 clamp(c->count-rows(c), 0, c->count));
            return none;
        }
        if(w != kui_front(ui) && kui_show(ui, w) < 0) return none;
        ui->capture = w;
        if(y < w->rect.y + KUI_TITLE_HEIGHT) {
            ui->closing = w->closable && inside(close_area(w), x, y);
            if(w->resizable) {
                for(int i = 1; i <= 2; ++i)
                    if(inside(title_button(w, i), x, y)) ui->title_button = i;
            }
            ui->dragging = !ui->closing && !ui->title_button && !w->fixed &&
                           w->state == KUI_NORMAL;
            ui->dx = x-w->rect.x;
            ui->dy = y-w->rect.y;
            return none;
        }
        if(w->resizable && w->state == KUI_NORMAL && inside(grip(w), x, y) && !c) {
            ui->resizing = true;
            ui->dx = w->rect.w-x;
            ui->dy = w->rect.h-y;
            return none;
        }
        ui->pressed = w->focus = c;
        if(c && c->kind == KUI_SCROLL) {
            conio_rect_t r = area(w, c);
            int pos = r.h > r.w ? y-r.y : x-r.x;
            int offset = pos - scroll_thumb(c);
            if(offset < 0 || offset >= 14) {
                int page = c->page ? c->page : 10;
                return change(w, c, c->value + (offset < 0 ? -page : page));
            }
            ui->scrolling = true;
            ui->row = offset;
        }
        if(c && list(c)) {
            conio_rect_t r = area(w, c);
            ui->row = (y-r.y)/KUI_ROW_HEIGHT;
            ui->scrolling = c->count > rows(c) && x >= r.x+r.w-8;
        }
    }
    kui_control_t *c = ui->pressed;
    bool closing = ui->closing, dragging = ui->dragging, scrolling = ui->scrolling;
    int button = ui->title_button;
    bool resizing = ui->resizing;
    if(!down) kui_cancel(ui);
    if(button && !down && inside(title_button(w, button), x, y)) {
        kui_window_state_t mode = button == 1 ? KUI_MAXIMIZED : KUI_MINIMIZED;
        kui_window_state(ui, w, w->state == mode ? KUI_NORMAL : mode);
        return (kui_event_t){KUI_RESIZED, w, NULL};
    }
    if(resizing) {
        int width = 116, height = KUI_TITLE_HEIGHT+12;
        for(unsigned i = 0; i < w->count; ++i) {
            conio_rect_t child = w->controls[i].rect;
            if(width < child.x+child.w) width = child.x+child.w;
            if(height < KUI_TITLE_HEIGHT+child.y+child.h)
                height = KUI_TITLE_HEIGHT+child.y+child.h;
        }
        w->rect.w = clamp(x+ui->dx, width, ui->width-w->rect.x);
        w->rect.h = clamp(y+ui->dy, height, ui->height-w->rect.y);
        return (kui_event_t){KUI_RESIZED, w, NULL};
    }
    if(closing && !down && inside(close_area(w), x, y)) return close_window(ui, w);
    if(dragging) {
        w->rect.x = clamp(x-ui->dx, 0, ui->width-w->rect.w);
        w->rect.y = clamp(y-ui->dy, 0, ui->height-w->rect.h);
    }
    if(!c || !interactive(c)) return none;
    conio_rect_t r = area(w, c);
    if(c->kind == KUI_SCROLL) {
        if(!scrolling) return none;
        int span = (r.h > r.w ? r.h : r.w)-14;
        int pos = clamp((r.h > r.w ? y-r.y : x-r.x)-ui->row, 0, span);
        return change(w, c, c->min + (pos*(c->max-c->min)+span/2)/span);
    }
    if(scrolling) {
        int size = clamp(r.h*rows(c)/c->count, 4, r.h);
        int range = r.h-size, pos = clamp(y-r.y-size/2, 0, range);
        c->first = (pos*(c->count-rows(c)) + range/2)/range;
        return none;
    }
    if(c->kind == KUI_SLIDER) {
        int p = clamp(x-r.x-5, 0, r.w-10);
        return change(w, c, c->min + (p*(c->max-c->min)+(r.w-10)/2)/(r.w-10));
    }
    if(down || !inside(r, x, y)) return none;
    if(c->kind == KUI_SPIN) return change(w, c, c->value+(x < r.x+r.w/2 ? -1 : 1)*(c->step ? c->step : 1));
    if(c->kind == KUI_EDIT) {
        int cols = (r.w-12)/8;
        int start_col = clamp((int)c->edit->cursor-cols+1, 0, 255);
        c->edit->cursor = clamp(start_col + (x-r.x-2)/8, 0, strlen(c->edit->text));
        return none;
    }
    if(list(c)) {
        int row = (y-r.y)/KUI_ROW_HEIGHT;
        if(row != ui->row || row >= rows(c) || c->first+row >= c->count) return none;
        c->value = c->first+row;
    }
    return activate(w, c);
}

#ifndef KUI_LAYOUT_H
#define KUI_LAYOUT_H
#include <stddef.h>
#include <dc/kui.h>

static inline int clamp(int n, int lo, int hi) {
    return n < lo ? lo : n > hi ? hi : n;
}

static inline bool inside(conio_rect_t r, int x, int y) {
    return x >= r.x && y >= r.y && x < r.x+r.w && y < r.y+r.h;
}

static inline conio_rect_t intersect(conio_rect_t a, conio_rect_t b) {
    int x = a.x > b.x ? a.x : b.x, y = a.y > b.y ? a.y : b.y;
    int end = a.x+a.w < b.x+b.w ? a.x+a.w : b.x+b.w;
    int bottom = a.y+a.h < b.y+b.h ? a.y+a.h : b.y+b.h;
    return (conio_rect_t){x,y,end > x ? end-x : 0,bottom > y ? bottom-y : 0};
}

/* Both hit testing and painting resolve the same tree, without allocating
   per-frame objects or changing the caller's design rectangles. */
conio_rect_t _kui_place(const kui_window_t *w, const kui_control_t *c, conio_rect_t *clip);
static inline conio_rect_t area(const kui_window_t *w, const kui_control_t *c) {
    return _kui_place(w, c, NULL);
}

static inline bool interactive(const kui_control_t *c) {
    return !c->hidden && !c->disabled && c->kind != KUI_IMAGE && c->kind != KUI_PLOT && c->kind != KUI_LABEL && c->kind != KUI_PROGRESS &&
        c->kind != KUI_SWATCH && c->kind != KUI_PANEL && c->kind != KUI_CUSTOM;
}

static inline bool available(const kui_window_t *w, const kui_control_t *c) {
    for(unsigned depth=0; depth<8; ++depth) {
        if(c->hidden || c->disabled || c->parent > w->count) return false;
        if(!c->parent) return true;
        c = &w->controls[c->parent-1];
    }
    return false;
}

static inline bool list(const kui_control_t *c) {
    return c->kind == KUI_LIST || c->kind == KUI_MENU || c->kind == KUI_TEXT;
}

static inline int rows(const kui_control_t *c) {
    return c->rect.h / KUI_ROW_HEIGHT;
}

static inline conio_rect_t visible(const kui_window_t *w) {
    conio_rect_t r = w->rect;
    if(w->state == KUI_MINIMIZED) r.h = KUI_TITLE_HEIGHT;
    return r;
}

static inline conio_rect_t title_button(const kui_window_t *w, int index) {
    return (conio_rect_t){w->rect.x+w->rect.w-26*(w->closable+index),
                         w->rect.y, 26, KUI_TITLE_HEIGHT};
}

static inline conio_rect_t grip(const kui_window_t *w) {
    return (conio_rect_t){w->rect.x+w->rect.w-12, w->rect.y+w->rect.h-12, 12, 12};
}

static inline int scroll_thumb(const kui_control_t *c, conio_rect_t r) {
    int span = r.h > r.w ? r.h : r.w;
    return (c->value-c->min)*(span-14)/(c->max-c->min);
}

static inline conio_rect_t close_area(const kui_window_t *w) {
    return (conio_rect_t){w->rect.x+w->rect.w-26, w->rect.y, 26, KUI_TITLE_HEIGHT};
}
#endif

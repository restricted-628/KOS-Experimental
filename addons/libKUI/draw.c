/* KallistiOS: window chrome and controls in the caller's Conio canvas. */
#include "layout.h"
#include <stdio.h>
#include <string.h>

#define INK   0xff101d2b
#define PAPER 0xffeef4fb
#define MUTED 0xff93a8be
#define FIELD 0xff101b2b
#define PANEL 0xff1d2b40
#define EDGE  0xff455970
#define LINE  0xff08111f

static void box(conio_canvas_t *c, int x, int y, int w, int h, uint32_t color) {
    conio_box(c, (conio_rect_t){x,y,w,h}, color);
}

static void face(conio_canvas_t *c, conio_rect_t r, uint32_t edge,
                 uint32_t top, uint32_t bottom) {
    conio_box(c, r, edge);
    conio_gradient(c, (conio_rect_t){r.x+1,r.y+1,r.w-2,r.h-2}, top, bottom);
}

static void button(conio_canvas_t *c, conio_rect_t r, bool hot, bool down,
                   uint32_t edge) {
    face(c, r, edge, down ? 0xff192839 : hot ? 0xff49647f : 0xff384e67,
         down ? 0xff30465b : hot ? 0xff344e67 : 0xff27394f);
    if(!down) box(c, r.x+1, r.y+1, r.w-2, 1, 0x24ffffff);
}

void kui_plot_push(kui_plot_t *plot, uint8_t height, uint32_t color) {
    plot->samples[plot->next] = height;
    plot->colors[plot->next] = color;
    plot->next = (plot->next+1) % KUI_SAMPLES;
    if(plot->used < KUI_SAMPLES) ++plot->used;
}

static void widget(const kui_context_t *ui, conio_canvas_t *c, const kui_window_t *w,
                   const kui_control_t *item, uint32_t accent) {
    if(item->hidden) return;
    conio_rect_t crop, r = _kui_place(w,item,&crop);
    conio_rect_t old = conio_get_clip(c);
    crop = intersect(old,crop);
    if(!crop.w || !crop.h) return;
    conio_clip(c,crop);
    bool active = available(w,item);
    bool focus = active && kui_front(ui) == w && w->focus == item && interactive(item);
    bool hot = active && ui->pointer_visible && kui_window_at(ui, ui->x, ui->y) == w &&
               interactive(item) && inside(crop, ui->x, ui->y) && inside(r, ui->x, ui->y);
    uint32_t fg = active ? PAPER : MUTED;
    bool down = ui->pressed == item;
    uint32_t edge = focus ? accent : hot ? 0xff829ab3 : EDGE;
    int x = r.x, y = r.y + (r.h-16)/2, mid = r.y + r.h/2;
    const char *name = item->text ? item->text : "";
    char value[16];
    switch(item->kind) {
        case KUI_PANEL:
            if(item->color) conio_box(c,r,item->color);
            break;
        case KUI_CUSTOM:
            conio_clip(c,intersect(crop,r));
            item->paint(c,r,item->data);
            conio_clip(c,crop);
            break;
        case KUI_LABEL: {
            int width = item->font == KUI_FONT_SMALL ? 6 : item->font == KUI_FONT_LARGE ? 12 : 8;
            conio_text_size(c, x, mid-width, item->color ? item->color : fg,
                            name, r.w/width, width, 2*width);
            break;
        }
        case KUI_BUTTON: {
            int len = strnlen(name, r.w/8);
            button(c, r, hot, down, edge);
            if(item->image) {
                if(!len || r.w < 32)
                    conio_image_draw(c,(conio_rect_t){x+2,r.y+2,r.w-4,r.h-4},item->image,true);
                else {
                    conio_image_draw(c,(conio_rect_t){x+4,y,16,16},item->image,true);
                    conio_text(c,x+24,y+down,fg,name,(r.w-24)/8);
                }
            }
            else conio_text(c, x+(r.w-len*8)/2, y+down, fg, name, len);
            break;
        }
        case KUI_CHECK:
            face(c, (conio_rect_t){x,mid-8,16,16}, edge, LINE, FIELD);
            if(item->value)
                conio_icon(c, x, mid-8, item->disabled ? MUTED : accent, CONIO_ICON_CHECK);
            conio_text(c, x+22, y, fg, name, (r.w-22)/8);
            break;
        case KUI_SWATCH:
            conio_box(c, r, EDGE);
            box(c, x+1, r.y+1, r.w-2, r.h-2, item->color);
            break;
        case KUI_PROGRESS:
        case KUI_SLIDER: {
            bool slider = item->kind == KUI_SLIDER;
            int pad = slider ? 5 : 0;
            int pos = pad + (item->value-item->min)*(r.w-2*pad)/(item->max-item->min);
            box(c, x, mid-3, r.w, 7, EDGE);
            box(c, x, mid-3, r.w, 6, LINE);
            box(c, x, mid-2, pos, 4, item->disabled ? MUTED : accent);
            if(slider) {
                face(c, (conio_rect_t){x+pos-5,mid-8,10,16}, LINE, fg, 0xff97aabe);
                box(c, x+pos-1, mid-4, 2, 8, INK);
            }
            break;
        }
        case KUI_SPIN: {
            face(c, r, edge, LINE, FIELD);
            snprintf(value, sizeof(value), "%d", item->value);
            int len = strnlen(value, (r.w-24)/8);
            int pad = clamp((r.w-8*len)/2, 12, 18);
            bool left = ui->x < x+r.w/2;
            button(c, (conio_rect_t){x,r.y,pad,r.h}, hot && left, down && left, edge);
            button(c, (conio_rect_t){x+r.w-pad,r.y,pad,r.h}, hot && !left, down && !left, edge);
            conio_text(c, x+pad/2-4, y, fg, "-", 1);
            conio_text(c, x+r.w-pad/2-4, y, fg, "+", 1);
            conio_text(c, x+r.w/2-len*4, y, fg, value, len);
            break;
        }
        case KUI_EDIT:
            face(c, r, edge, LINE, FIELD);
            conio_edit_draw(c, x+6, y, fg, item->edit, (r.w-12)/8, focus);
            break;
        case KUI_SCROLL: {
            int pos = scroll_thumb(item,r);
            face(c, r, edge, LINE, FIELD);
            if(r.h > r.w) box(c, x, r.y+pos, r.w, 14, focus || hot ? accent : fg);
            else box(c, x+pos, r.y, 14, r.h, focus || hot ? accent : fg);
            break;
        }
        case KUI_IMAGE:
            if(item->fit && !item->parent) {
                r.w = clamp(w->rect.x+w->rect.w-r.x-12, r.w, ui->width);
                r.h = clamp(w->rect.y+w->rect.h-r.y-12, r.h, ui->height);
            }
            if(item->image) conio_image_draw(c, r, item->image, item->fit);
            break;
        case KUI_PLOT: {
            const kui_plot_t *plot = item->plot;
            conio_box(c, r, FIELD);
            for(unsigned j = 0; j < plot->used; ++j) {
                unsigned offset = KUI_SAMPLES-plot->used+j;
                unsigned i = (plot->next+offset) % KUI_SAMPLES;
                int left = (int)offset*r.w/KUI_SAMPLES;
                int right = (int)(offset+1)*r.w/KUI_SAMPLES;
                int height = (plot->samples[i]*r.h+254)/255;
                box(c, x+left, r.y+r.h-height, right-left, height,
                    plot->colors[i] ? plot->colors[i] : accent);
            }
            break;
        }
        case KUI_TEXT:
        case KUI_MENU:
        case KUI_LIST:
            face(c, r, focus ? accent : EDGE, 0xff101c2b, 0xff0e1826);
            for(int j = 0; j < rows(item) && j+item->first < item->count; ++j) {
                int i = j+item->first, top = r.y+j*KUI_ROW_HEIGHT;
                bool selected = item->kind != KUI_TEXT && i == item->value;
                if(selected || (hot && ui->y >= top && ui->y < top+KUI_ROW_HEIGHT))
                    box(c, x+1, top+1, r.w-2, KUI_ROW_HEIGHT-2, selected ? 0xff324e68 : PANEL);
                if(selected) box(c, x+1, top+1, 3, KUI_ROW_HEIGHT-2, accent);
                bool branch = item->kind == KUI_MENU && item->submenus && item->submenus[i];
                conio_text(c, x+8, top+2, fg, item->items[i], (r.w-(branch ? 24 : 16))/8);
                if(branch) conio_text(c,x+r.w-14,top+2,accent,">",1);
            }
            if(item->count > rows(item)) {
                int size = clamp(r.h*rows(item)/item->count, 4, r.h);
                int offset = (r.h-size)*item->first/(item->count-rows(item));
                box(c, x+r.w-4, r.y+offset, 3, size, MUTED);
            }
            break;
    }
    if(focus && (item->kind == KUI_SLIDER || item->kind == KUI_CHECK))
        box(c, x, r.y+r.h-1, r.w, 1, accent);
    conio_clip(c,old);
}

static void title_action(conio_canvas_t *c, const kui_context_t *ui, conio_rect_t r,
                         conio_icon_t icon, bool active) {
    bool hot = active && ui->pointer_visible && inside(r, ui->x, ui->y);
    if(hot)
        box(c, r.x+1, r.y+1, r.w-2, r.h-2,
            icon == CONIO_ICON_CLOSE ? 0xffbd4855 : 0xff506a86);
    conio_icon(c, r.x+(r.w-16)/2, r.y+(r.h-16)/2, active ? PAPER : MUTED, icon);
}

void kui_draw(const kui_context_t *ui, conio_canvas_t *c) {
    for(unsigned i = 0; i < ui->count; ++i) {
        const kui_window_t *w = ui->stack[i];
        conio_rect_t r = visible(w);
        uint32_t accent = w->accent ? w->accent : 0xff62e4cb;
        bool active = w == kui_front(ui);
        if(w->modal && !w->menu_parent) box(c, 0, 0, ui->width, ui->height, 0x9807101d);
        /* Two shadow edges keep the active frame readable over game footage. */
        box(c, r.x+4, r.y+6, r.w, r.h, 0x50000000);
        box(c, r.x+2, r.y+3, r.w, r.h, 0x64000000);
        face(c, r, active ? 0xff627f96 : EDGE, PANEL, 0xff192638);
        conio_gradient(c, (conio_rect_t){r.x+1,r.y+1,r.w-2,KUI_TITLE_HEIGHT-2},
                       active ? 0xff384e65 : 0xff2a3c50, active ? 0xff24394f : 0xff1f3042);
        box(c, r.x+1, r.y+KUI_TITLE_HEIGHT-1, r.w-2, 1, LINE);
        box(c, r.x+1, r.y+1, 4, KUI_TITLE_HEIGHT-2, active ? accent : EDGE);
        int buttons = w->closable + (w->resizable ? 2 : 0);
        conio_text(c, r.x+14, r.y+5, active ? PAPER : 0xffc1cfde,
                   w->title, (r.w-18-26*buttons)/8);
        if(w->resizable) {
            title_action(c, ui, title_button(w, 2),
                         w->state == KUI_MINIMIZED ? CONIO_ICON_RESTORE : CONIO_ICON_MINIMIZE, active);
            title_action(c, ui, title_button(w, 1),
                         w->state == KUI_MAXIMIZED ? CONIO_ICON_RESTORE : CONIO_ICON_MAXIMIZE, active);
        }
        if(w->closable) title_action(c, ui, close_area(w), CONIO_ICON_CLOSE, active);
        if(w->state == KUI_MINIMIZED) continue;
        if(w->resizable && w->state == KUI_NORMAL)
            conio_icon(c, r.x+r.w-16, r.y+r.h-16, MUTED, CONIO_ICON_GRIP);
        for(unsigned j = 0; j < w->count; ++j)
            widget(ui, c, w, &w->controls[j], accent);
    }
    if(ui->pointer_visible) {
        if(ui->cursor)
            conio_image_draw(c, (conio_rect_t){ui->x-ui->hotspot_x, ui->y-ui->hotspot_y,
                             ui->cursor_width,ui->cursor_height}, ui->cursor, false);
        else conio_icon(c, ui->x, ui->y, PAPER, CONIO_ICON_POINTER);
    }
}

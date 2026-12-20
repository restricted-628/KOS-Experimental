/* KallistiOS: caller-driven text and panel drawing. */
#ifndef CONIO_CANVAS_H
#define CONIO_CANVAS_H

#include <stdbool.h>
#include <stdint.h>
#include <sys/cdefs.h>
__BEGIN_DECLS

/* ASCII or nonprinting scan code shifted left eight bits. Applications
   can send these same keys from a controller or a synthetic event. */
enum {
    CONIO_KEY_ESCAPE = 27, CONIO_KEY_ENTER = 13, CONIO_KEY_BACKSPACE = 8,
    CONIO_KEY_TAB = 9, CONIO_KEY_GRAVE = 0x3500, CONIO_KEY_F6 = 0x3f00,
    CONIO_KEY_BACK_TAB = 0x0f00, CONIO_KEY_F1 = 0x3a00, CONIO_KEY_F12 = 0x4500,
    CONIO_KEY_HOME = 0x4a00, CONIO_KEY_PAGE_UP = 0x4b00,
    CONIO_KEY_DELETE = 0x4c00, CONIO_KEY_END = 0x4d00,
    CONIO_KEY_PAGE_DOWN = 0x4e00, CONIO_KEY_RIGHT = 0x4f00,
    CONIO_KEY_LEFT = 0x5000, CONIO_KEY_DOWN = 0x5100, CONIO_KEY_UP = 0x5200
};

/* Pass kbd_queue_pop(device, false) and the region from kbd_get_info().
   Returns -1 for no key. Unmapped nonprinting keys remain distinct. */
int conio_translate_key(int raw, unsigned region);

typedef struct conio_edit {
    char text[256];
    unsigned cursor;
} conio_edit_t;

void conio_edit_set(conio_edit_t *edit, const char *text);
bool conio_edit_key(conio_edit_t *edit, int key);

typedef struct conio_canvas conio_canvas_t;
typedef struct conio_rect { int x, y, w, h; } conio_rect_t;
struct pvr_render_ticket;

/* One thread, one live PVR lifetime. No scene or list ownership.
   Begin inside the open translucent polygon list. After a successful begin
   always finish the scene tracked and bind its ticket, even on draw error. */
conio_canvas_t *conio_canvas_create(unsigned width, unsigned height);
int conio_canvas_begin(conio_canvas_t *canvas, float z);
int conio_canvas_status(const conio_canvas_t *canvas);
int conio_canvas_bind(conio_canvas_t *canvas, const struct pvr_render_ticket *ticket);
/* EBUSY retains the atlas through unbound or incomplete uses. */
int conio_canvas_destroy(conio_canvas_t *canvas);

conio_rect_t conio_canvas_bounds(const conio_canvas_t *canvas);
void conio_box(conio_canvas_t *canvas, conio_rect_t rect, uint32_t argb);
/* Vertical shading across the visible portion of a rectangle. */
void conio_gradient(conio_canvas_t *canvas, conio_rect_t rect, uint32_t top, uint32_t bottom);

/* 16x16 masks in the shared atlas. The pointer has its own dark outline. */
typedef enum conio_icon {
    CONIO_ICON_CHECK, CONIO_ICON_CLOSE, CONIO_ICON_MINIMIZE, CONIO_ICON_MAXIMIZE,
    CONIO_ICON_RESTORE, CONIO_ICON_GRIP, CONIO_ICON_POINTER, CONIO_ICON_PROMPT
} conio_icon_t;
void conio_icon(conio_canvas_t *canvas, int x, int y, uint32_t argb, conio_icon_t icon);

/* Scale the built-in 8x16 cells to 1..64 pixels on either axis. */
void conio_text_size(conio_canvas_t *canvas, int x, int y, uint32_t argb,
                     const char *text, int columns, int width, int height);
void conio_text(conio_canvas_t *canvas, int x, int y, uint32_t argb,
                const char *text, int columns);
/* Set an absolute pixel clip and return the previous clip. The canvas
   resets to full bounds on begin. Empty rectangles suppress all drawing. */
conio_rect_t conio_clip(conio_canvas_t *canvas, conio_rect_t rect);
conio_rect_t conio_get_clip(const conio_canvas_t *canvas);
/* Draw a borrowed, prepared texture. See <conio/image.h>. */
typedef struct conio_image conio_image_t;
/* A borrowed 16-column by 8-row ASCII sheet. NULL restores the minifont.
   The caller retains the sheet and VRAM through the last consuming ticket. */
void conio_canvas_font(conio_canvas_t *canvas, const conio_image_t *sheet);
void conio_image_draw(conio_canvas_t *canvas, conio_rect_t rect,
                      const conio_image_t *image, bool preserve_aspect);
void conio_edit_draw(conio_canvas_t *canvas, int x, int y, uint32_t argb,
                     const conio_edit_t *edit, int columns, bool caret);

__END_DECLS
#endif

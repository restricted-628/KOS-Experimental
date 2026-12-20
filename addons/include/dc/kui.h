/* KallistiOS: caller-owned windows and controls for Dreamcast. */
#ifndef DC_KUI_H
#define DC_KUI_H

#include <conio/canvas.h>
__BEGIN_DECLS

#define KUI_MAX_WINDOWS 12
#define KUI_TITLE_HEIGHT 26
#define KUI_ROW_HEIGHT 20

typedef enum {
    KUI_LABEL, KUI_BUTTON, KUI_CHECK, KUI_SLIDER, KUI_SPIN, KUI_EDIT,
    KUI_LIST, KUI_MENU, KUI_SWATCH, KUI_PROGRESS, KUI_SCROLL, KUI_IMAGE, KUI_TEXT, KUI_PLOT, KUI_PANEL, KUI_CUSTOM
} kui_kind_t;

/* Fixed-size series. Zero-initialize. A nonzero color overrides the accent. */
#define KUI_SAMPLES 96
typedef struct kui_plot {
    uint8_t samples[KUI_SAMPLES];
    uint32_t colors[KUI_SAMPLES];
    unsigned next, used;
} kui_plot_t;
void kui_plot_push(kui_plot_t *plot, uint8_t height, uint32_t color);

typedef enum { KUI_FONT_NORMAL, KUI_FONT_SMALL, KUI_FONT_LARGE } kui_font_t;

/* Rectangles are in pixels relative to the client area below the title.
   Keep strings, item arrays and editors alive while the window is shown.
   Slider, spin and progress use inclusive min/max. A list or menu has a
   zero-based value, count string entries and a first visible row. */
enum { KUI_ANCHOR_RIGHT = 1, KUI_ANCHOR_BOTTOM = 2,
       KUI_STRETCH_X = 4, KUI_STRETCH_Y = 8 };
typedef enum { KUI_ABSOLUTE, KUI_ROW, KUI_COLUMN } kui_flow_t;
struct kui_window;
typedef void (*kui_paint_t)(conio_canvas_t *, conio_rect_t, void *);
typedef struct kui_control {
    kui_kind_t kind;
    conio_rect_t rect;
    const char *text;
    bool disabled;
    int value, min, max;
    const char *const *items;
    int count, first;
    conio_edit_t *edit;
    uint32_t color;
    int step, page; /* Zero defaults to 1 and 10. */
    const conio_image_t *image;
    const kui_plot_t *plot;
    bool hidden;
    kui_font_t font; /* Label cell size. */
    bool fit; /* Scale image to remaining client area, preserving aspect. */
    /* Zero for the window, otherwise the index of an earlier panel plus one.
       Panel children use local coordinates. Row/column flow adds the sizes
       of preceding visible siblings and the configured gap. */
    unsigned parent, anchors;
    kui_flow_t flow;
    uint16_t gap, content_width, content_height;
    int scroll_x, scroll_y;
    unsigned radio_group; /* Nonzero groups are exclusive within a panel. */
    struct kui_window *const *submenus; /* KUI_MENU, count entries, NULL for leaves. */
    kui_paint_t paint; /* KUI_CUSTOM, confined to the control clip. */
    void *data;
} kui_control_t;

typedef enum { KUI_NORMAL, KUI_MINIMIZED, KUI_MAXIMIZED } kui_window_state_t;

typedef struct kui_window {
    const char *title;
    conio_rect_t rect;
    kui_control_t *controls;
    unsigned count;
    bool modal, fixed, closable;
    uint32_t accent; /* Zero selects the default accent. */
    kui_control_t *focus;
    bool resizable; /* Enables title buttons and the lower right grip. */
    kui_window_state_t state;
    conio_rect_t restore;
    int design_width, design_height;
    struct kui_window *menu_parent; /* Managed while a submenu is open. */
} kui_window_t;

typedef struct kui_context {
    int width, height, x, y;
    kui_window_t *stack[KUI_MAX_WINDOWS];
    unsigned count;
    kui_window_t *capture;
    kui_control_t *pressed;
    int dx, dy, row;
    bool down, dragging, closing, scrolling, pointer_visible;
    bool resizing;
    int title_button;
    const conio_image_t *cursor;
    int cursor_width, cursor_height, hotspot_x, hotspot_y;
} kui_context_t;

typedef enum { KUI_NONE, KUI_CHANGE, KUI_ACTIVATE, KUI_CLOSED, KUI_RESIZED } kui_action_t;
typedef struct kui_event {
    kui_action_t action;
    kui_window_t *window;
    kui_control_t *control;
} kui_event_t;

/* Initialize an empty UI. Show validates and raises a window. A modal
   window blocks all lower windows until dismissed. Only show a given
   window in one UI at a time. Keep control storage stable until dismissal. */
int kui_init(kui_context_t *ui, int width, int height);
int kui_show(kui_context_t *ui, kui_window_t *window);
void kui_dismiss(kui_context_t *ui, kui_window_t *window);
kui_window_t *kui_front(const kui_context_t *ui);
kui_window_t *kui_window_at(const kui_context_t *ui, int x, int y);
kui_window_t *kui_find(const kui_context_t *ui, const char *title);
int kui_window_state(kui_context_t *ui, kui_window_t *window, kui_window_state_t state);
conio_rect_t kui_client(const kui_window_t *window);

/* Update before drawing. Process each returned event before the next call.
   Feed absolute pointer positions and held state, with positive wheel for
   scrolling up. Cancel capture when another input owner takes focus. */
kui_event_t kui_pointer(kui_context_t *ui, int x, int y, bool down, int wheel);
kui_event_t kui_key(kui_context_t *ui, int key);
/* Borrow a prepared cursor until replaced and the final render retires.
   Pass NULL to restore the built-in arrow. */
int kui_cursor(kui_context_t *ui, const conio_image_t *image,
               int width, int height, int hot_x, int hot_y);
void kui_cancel(kui_context_t *ui);
void kui_draw(const kui_context_t *ui, conio_canvas_t *canvas);

__END_DECLS
#endif

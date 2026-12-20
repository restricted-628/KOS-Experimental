/* KallistiOS: optional application-side debug panels. */
#ifndef DC_KUI_INSPECTOR_H
#define DC_KUI_INSPECTOR_H
#include <dc/kui.h>
#include <conio/image.h>
__BEGIN_DECLS

typedef enum {
    KUI_SYSTEM, KUI_TIMING, KUI_TEXTURES, KUI_PERIPHERALS, KUI_MARKERS, KUI_THREADS, KUI_HEAP
} kui_page_t;

typedef struct kui_asset {
    const char *name;
    const conio_image_t *image;
} kui_asset_t;

typedef struct kui_inspector {
    kui_window_t window;
    kui_control_t controls[33];
    conio_image_t view;
    int last_asset;
    /* Optional borrowed ARGB8888 mirror of the 1024 palette entries. */
    const uint32_t *palette;
    /* Optional app decoder for mips smaller than the PVR's 8x8 minimum.
       Fill width*height ARGB8888 pixels in row order. Return zero on success. */
    int (*tiny_mip)(const kui_asset_t *, unsigned level, unsigned bank, uint32_t *pixels);
    kui_plot_t heap;
    int baseline, peak;
    bool have_baseline;
    char thread_text[5][41];
    const char *thread_lines[5];
    int thread_ids[5];
    int thread_page, selected_tid;
    char text[6][42];
    kui_plot_t timing, markers;
    const kui_asset_t *assets;
    unsigned count;
    const char *marker;
} kui_inspector_t;

/* Initialize once before showing. Assets and marker strings remain borrowed.
   Dispatch like any KUI window. Call update before drawing, from the game
   thread with PVR and Maple initialized. No callback or IRQ installation. */
int kui_inspector_init(kui_inspector_t *panel, const kui_asset_t *assets, unsigned count);
int kui_inspector_show(kui_context_t *ui, kui_inspector_t *panel, kui_page_t page);
void kui_inspector_update(kui_inspector_t *panel);
/* One application measurement in microseconds. 33.3 ms fills the graph. */
void kui_inspector_mark(kui_inspector_t *panel, const char *name,
                        unsigned usec, uint32_t color);

__END_DECLS
#endif

/* KallistiOS: shared application-owned Conio overlay.
   Copyright (C) 2026 Joseph Black */
#include <dc/minifont.h>
#include <dc/maple/keyboard.h>
#include <dc/pvr.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "image.h"

int conio_translate_key(int raw, unsigned region) {
    if(raw < 0) return -1;
    unsigned code = raw & 255;
    if(!code || code >= KBD_MAX_KEYS) return -1;
    switch(code) {
        case KBD_KEY_ENTER:
        case KBD_KEY_PAD_ENTER: return CONIO_KEY_ENTER;
        case KBD_KEY_TAB:
            return ((raw >> 8) & KBD_MOD_SHIFT) ? CONIO_KEY_BACK_TAB : CONIO_KEY_TAB;
        case KBD_KEY_ESCAPE: return CONIO_KEY_ESCAPE;
        case KBD_KEY_BACKSPACE: return CONIO_KEY_BACKSPACE;
    }
    kbd_mods_t mods = {.raw = (raw >> 8) & 255};
    kbd_leds_t leds = {.raw = (raw >> 16) & 255};
    unsigned char ch = kbd_key_to_ascii(code, region, mods, leds);
    return ch ? ch : (int)(code << 8);
}

struct conio_canvas {
    pvr_poly_hdr_t header;
    pvr_ptr_t atlas;
    conio_rect_t bounds, clip;
    const conio_image_t *font;
    float z;
    int error;
    pvr_render_id_t pending;
    pvr_render_ticket_t uses[4];
    unsigned slot;
};

/* The top 16 rows are outside printable ASCII. Each row mask starts at
   the leftmost pixel, with transparent space around the visible symbol. */
static void build_icons(uint16_t *pixels) {
    static const uint16_t masks[][16] = {
        [CONIO_ICON_CHECK] = {0,0,0,0x0006,0x000e,0x001c,0x0038,0x1870,
                              0x1ce0,0x0fc0,0x0780,0x0300},
        [CONIO_ICON_CLOSE] = {0,0,0,0x180c,0x0c18,0x0630,0x0360,0x01c0,
                              0x0360,0x0630,0x0c18,0x180c},
        [CONIO_ICON_MINIMIZE] = {[10]=0x1ff8,0x1ff8},
        [CONIO_ICON_MAXIMIZE] = {0,0,0,0x1ff8,0x1ff8,0x1008,0x1008,0x1008,
                                 0x1008,0x1008,0x1008,0x1ff8},
        [CONIO_ICON_RESTORE] = {0,0,0x07fc,0x07fc,0x0404,0x1ff4,0x1ff4,0x1014,
                                0x1014,0x101c,0x1010,0x1010,0x1ff0},
        [CONIO_ICON_GRIP] = {[4]=0x000c,0x000c,0,0,0x00cc,0x00cc,0,0,0x0ccc,0x0ccc},
        [CONIO_ICON_POINTER] = {0,0,0x4000,0x6000,0x7000,0x7800,0x7c00,0x7e00,
                                0x7f00,0x7f80,0x7300,0x4300,0x0180,0x0180,0x00c0},
        [CONIO_ICON_PROMPT] = {0,0,0,0x3000,0x1800,0x0c00,0x0600,0x0300,
                               0x0600,0x0c00,0x1800,0x30fc}
    };
    static const uint16_t outline[] = {0x8000,0xc000,0xe000,0xf000,0xf800,0xfc00,
        0xfe00,0xff00,0xff80,0xffc0,0xffe0,0xf780,0xc3c0,0x83c0,0x01e0,0x01e0};
    for(unsigned i = 0; i < sizeof(masks)/sizeof(*masks); ++i) {
        for(int y = 0; y < 16; ++y) {
            for(int x = 0; x < 16; ++x) {
                uint16_t bit = 0x8000 >> x;
                uint16_t *pixel = &pixels[y*128+i*16+x];
                if(masks[i][y] & bit) *pixel = 0xffff;
                else if(i == CONIO_ICON_POINTER && (outline[y] & bit)) *pixel = 0xf011;
            }
        }
    }
}

/* Draw on two backgrounds to recover coverage without changing the global
   minifont color. The final cell is solid white for untextured shapes. */
static void build_font(uint16_t *pixels) {
    for(int ch = 33; ch <= 126; ++ch) {
        uint16_t black[8*16] = {0}, white[8*16];
        memset(white, 0xff, sizeof(white));
        minifont_draw(black, 8, ch);
        minifont_draw(white, 8, ch);
        unsigned start = ch/16 * 16*128 + ch%16 * 8;
        for(int i = 0; i < 128; ++i)
            pixels[start + (i/8)*128 + i%8] = black[i] == white[i] ? 0xffff : 0;
    }
    pixels[128*128 - 1] = 0xffff;
}

conio_canvas_t *conio_canvas_create(unsigned w, unsigned h) {
    pvr_pipeline_status_t status;
    if(w < 160 || h < 96 || w > 4096 || h > 4096) {
        errno = EINVAL;
        return NULL;
    }
    if(pvr_get_pipeline_status(&status) < 0) return NULL;
    conio_canvas_t *c = aligned_alloc(32, (sizeof(*c)+31) & ~(size_t)31);
    if(!c) return NULL;
    *c = (conio_canvas_t){.bounds = {0, 0, w, h}, .clip = {0, 0, w, h}};
    const size_t size = 128*128*sizeof(uint16_t);
    uint16_t *pixels = aligned_alloc(32, size);
    if(!pixels || !(c->atlas = pvr_mem_malloc(size))) {
        free(pixels);
        free(c);
        errno = ENOMEM;
        return NULL;
    }
    memset(pixels, 0, size);
    build_font(pixels);
    build_icons(pixels);
    pvr_txr_load(pixels, c->atlas, size);
    free(pixels);
    pvr_poly_cxt_t ctx;
    pvr_poly_cxt_txr(&ctx, PVR_LIST_TR_POLY, PVR_TXRFMT_ARGB4444 |
                     PVR_TXRFMT_NONTWIDDLED, 128, 128, c->atlas, PVR_FILTER_NONE);
    ctx.gen.culling = PVR_CULLING_NONE;
    ctx.depth.comparison = PVR_DEPTHCMP_ALWAYS;
    ctx.depth.write = PVR_DEPTHWRITE_DISABLE;
    ctx.txr.env = PVR_TXRENV_MODULATEALPHA;
    pvr_poly_compile(&c->header, &ctx);
    return c;
}

static int fail(int error) {
    errno = error;
    return -1;
}

static int reap(conio_canvas_t *c) {
    for(unsigned i = 0; i < 4; ++i) {
        if(!c->uses[i].id) continue;
        pvr_render_stage_t stage;
        if(pvr_render_ticket_get_stage(&c->uses[i], &stage) < 0) return -1;
        if(stage >= PVR_RENDER_STAGE_COMPLETE) c->uses[i].id = 0;
    }
    return 0;
}

int conio_canvas_destroy(conio_canvas_t *c) {
    if(!c) return fail(EINVAL);
    if(c->pending) return fail(EBUSY);
    if(reap(c) < 0) return -1;
    for(unsigned i = 0; i < 4; ++i)
        if(c->uses[i].id) return fail(EBUSY);
    pvr_mem_free(c->atlas);
    free(c);
    return 0;
}

int conio_canvas_begin(conio_canvas_t *c, float z) {
    pvr_pipeline_status_t status;
    if(!c || !(z > 0 && z <= 65535)) return fail(EINVAL);
    if(c->pending) return fail(EBUSY);
    if(reap(c) < 0 || pvr_get_pipeline_status(&status) < 0) return -1;
    if(!status.scene_active || !status.scene_render_id ||
       status.open_list != PVR_LIST_TR_POLY ||
       !(status.enabled_lists & (1u << PVR_LIST_TR_POLY))) return fail(EPERM);
    for(c->slot = 0; c->slot < 4 && c->uses[c->slot].id; ++c->slot) {}
    if(c->slot == 4) return fail(EBUSY);
    c->clip = c->bounds;
    c->z = z;
    c->error = 0;
    c->pending = status.scene_render_id;
    if(pvr_prim(&c->header, sizeof(c->header)) < 0) c->error = errno ? errno : EIO;
    return 0;
}

int conio_canvas_status(const conio_canvas_t *c) {
    if(!c || !c->pending) return fail(EINVAL);
    return c->error ? fail(c->error) : 0;
}

int conio_canvas_bind(conio_canvas_t *c, const pvr_render_ticket_t *ticket) {
    pvr_render_stage_t stage;
    if(!c || !ticket || !c->pending || c->pending != ticket->id) return fail(EINVAL);
    if(pvr_render_ticket_get_stage(ticket, &stage) < 0) return -1;
    c->uses[c->slot] = *ticket;
    c->pending = 0;
    return 0;
}

conio_rect_t conio_canvas_bounds(const conio_canvas_t *c) {
    return c->bounds;
}

conio_rect_t conio_get_clip(const conio_canvas_t *c) {
    return c->clip;
}

conio_rect_t conio_clip(conio_canvas_t *c, conio_rect_t r) {
    conio_rect_t old = c->clip;
    c->clip = (conio_rect_t){0};
    if(r.w <= 0 || r.h <= 0 || r.x >= c->bounds.w || r.y >= c->bounds.h ||
       r.x <= -r.w || r.y <= -r.h) return old;
    if(r.x < 0) { r.w += r.x; r.x = 0; }
    if(r.y < 0) { r.h += r.y; r.y = 0; }
    if(r.w > c->bounds.w-r.x) r.w = c->bounds.w-r.x;
    if(r.h > c->bounds.h-r.y) r.h = c->bounds.h-r.y;
    c->clip = r;
    return old;
}

void conio_canvas_font(conio_canvas_t *c, const conio_image_t *sheet) {
    c->font = sheet;
}

/* Pixel-aligned rectangular clipping. A glyph's UV origin moves with its
   clipped edge so the first row can slide past the top of the display. */
static void quad(conio_canvas_t *c, conio_rect_t r, uint32_t color, uint32_t lower, int ch) {
    conio_rect_t clip = c->clip;
    int right = clip.x+clip.w, bottom = clip.y+clip.h;
    if(!c->pending || c->error || r.w <= 0 || r.h <= 0 || !clip.w || !clip.h ||
       r.x >= right || r.y >= bottom || r.x <= clip.x-r.w || r.y <= clip.y-r.h) return;
    int x = r.x < clip.x ? clip.x : r.x, y = r.y < clip.y ? clip.y : r.y;
    if(r.w < right-r.x) right = r.x+r.w;
    if(r.h < bottom-r.y) bottom = r.y+r.h;
    float u = 127.5f/128, v = u, u2 = u, v2 = v;
    if(ch >= 128) {
        u = ((ch-128)*16 + x-r.x)/128.0f;
        v = (y-r.y)/128.0f;
        u2 = u + (right-x)/128.0f;
        v2 = v + (bottom-y)/128.0f;
    }
    else if(ch < 0) {
        u = (float)(x-r.x)/r.w;
        v = (float)(y-r.y)/r.h;
        u2 = (float)(right-r.x)/r.w;
        v2 = (float)(bottom-r.y)/r.h;
    }
    else if(ch && (r.w != 8 || r.h != 16)) {
        float du = 8.0f/(128*r.w), dv = 16.0f/(128*r.h);
        u = (ch%16)/16.0f + (x-r.x)*du;
        v = (ch/16)/8.0f + (y-r.y)*dv;
        u2 = u + (right-x)*du;
        v2 = v + (bottom-y)*dv;
    }
    else if(ch) {
        u = (ch%16*8 + x-r.x) / 128.0f;
        v = (ch/16*16 + y-r.y) / 128.0f;
        u2 = u + (right-x)/128.0f;
        v2 = v + (bottom-y)/128.0f;
    }
    float z = c->z;
    c->z += 0.015625f;
    _Alignas(32) pvr_vertex_t vertices[4] = {
        {.flags=PVR_CMD_VERTEX, .x=x, .y=y, .z=z, .u=u, .v=v, .argb=color},
        {.flags=PVR_CMD_VERTEX, .x=right, .y=y, .z=z, .u=u2, .v=v, .argb=color},
        {.flags=PVR_CMD_VERTEX, .x=x, .y=bottom, .z=z, .u=u, .v=v2, .argb=lower},
        {.flags=PVR_CMD_VERTEX_EOL, .x=right, .y=bottom, .z=z, .u=u2, .v=v2, .argb=lower}
    };
    if(pvr_prim(vertices, sizeof(vertices)) < 0) c->error = errno ? errno : EIO;
}

int conio_image_init(conio_image_t *image, const pvr_txr_surface_t *surface,
                     unsigned palette) {
    pvr_poly_cxt_t ctx;
    pvr_ptr_t address;

    if(!image || !surface || !surface->vram || surface->width < 8 ||
       surface->height < 8 || surface->width > 1024 || surface->height > 1024 ||
       (surface->width & (surface->width-1)) || (surface->height & (surface->height-1)))
        return fail(EINVAL);
    uint32_t format = pvr_txr_surface_pvr_format(surface);
    if(format == UINT32_MAX || pvr_txr_surface_get_texture_address(surface, &address) < 0)
        return -1;
    if(surface->format == PVR_TXR_SURFACE_PAL4BPP && palette < 64)
        format |= PVR_TXRFMT_4BPP_PAL(palette);
    else if(surface->format == PVR_TXR_SURFACE_PAL8BPP && palette < 4)
        format |= PVR_TXRFMT_8BPP_PAL(palette);
    else if(palette) return fail(EINVAL);

    pvr_poly_cxt_txr(&ctx, PVR_LIST_TR_POLY, format, surface->width,
                     surface->height, address, PVR_FILTER_NONE);
    ctx.gen.culling = PVR_CULLING_NONE;
    ctx.depth.comparison = PVR_DEPTHCMP_ALWAYS;
    ctx.depth.write = PVR_DEPTHWRITE_DISABLE;
    ctx.txr.env = PVR_TXRENV_MODULATEALPHA;
    ctx.txr.mipmap = surface->mipmapped;
    pvr_poly_compile(&image->header, &ctx);
    image->width = surface->width;
    image->height = surface->height;
    image->bytes = surface->byte_size;
    image->format = format;
    image->surface = *surface;
    image->surface.owns_vram = false;
    image->palette = palette;
    return 0;
}

int conio_image_view(conio_image_t *view, const conio_image_t *source,
                     unsigned level, unsigned bank) {
    if(!view || !source || view == source) return fail(EINVAL);
    const pvr_txr_surface_t *s = &source->surface;
    if(!level) return conio_image_init(view,s,bank);
    pvr_txr_surface_t slice;
    pvr_txr_level_info_t info;
    if(pvr_txr_surface_get_level(s,level,&info)) return -1;
    if(info.width < 8 || info.height < 8) return fail(ERANGE);
    /* The smaller levels precede this one. Keep the original chain base,
       including any shared VQ codebook, and reduce the top dimensions. */
    int rc = s->codebook_size ?
        pvr_txr_surface_bind_vq(&slice,s->vram,s->capacity,info.width,info.height,
                                s->format,s->codebook_size/8,true) :
        pvr_txr_surface_bind(&slice,s->vram,s->capacity,info.width,info.height,
                             s->format,s->layout,true);
    if(rc) return -1;
    return conio_image_init(view,&slice,bank);
}

void conio_image_draw(conio_canvas_t *c, conio_rect_t r, const conio_image_t *image,
                      bool preserve_aspect) {
    if(!c->pending || c->error || r.w <= 0 || r.h <= 0) return;
    if(preserve_aspect) {
        int64_t width = (int64_t)r.h*image->width/image->height;
        if(width < r.w) r.w = width > 0 ? (int)width : 1;
        else {
            int64_t height = (int64_t)r.w*image->height/image->width;
            r.h = height > 0 ? (int)height : 1;
        }
    }
    if(pvr_prim(&image->header, sizeof(image->header)) < 0) {
        c->error = errno ? errno : EIO;
        return;
    }
    quad(c, r, 0xffffffff, 0xffffffff, -1);
    if(pvr_prim(&c->header, sizeof(c->header)) < 0) c->error = errno ? errno : EIO;
}

void conio_box(conio_canvas_t *c, conio_rect_t r, uint32_t color) {
    quad(c, r, color, color, 0);
}

void conio_gradient(conio_canvas_t *c, conio_rect_t r, uint32_t top, uint32_t bottom) {
    quad(c, r, top, bottom, 0);
}

void conio_icon(conio_canvas_t *c, int x, int y, uint32_t color, conio_icon_t icon) {
    if((unsigned)icon <= CONIO_ICON_PROMPT)
        quad(c, (conio_rect_t){x,y,16,16}, color, color, 128+icon);
}

void conio_text_size(conio_canvas_t *c, int x, int y, uint32_t color,
                     const char *text, int columns, int width, int height) {
    if(width < 1 || height < 1 || width > 64 || height > 64) return;
    if(!c->pending || c->error) return;
    if(c->font && pvr_prim(&c->font->header, sizeof(c->font->header)) < 0) {
        c->error = errno ? errno : EIO;
        return;
    }
    while(columns > 0 && x < c->bounds.w && *text) {
        int ch = (unsigned char)*text++;
        if(ch > 32 && ch <= 126) quad(c, (conio_rect_t){x, y, width, height}, color, color, ch);
        x += width;
        --columns;
    }
    if(c->font && pvr_prim(&c->header, sizeof(c->header)) < 0)
        c->error = errno ? errno : EIO;
}

void conio_text(conio_canvas_t *c, int x, int y, uint32_t color,
                const char *text, int columns) {
    conio_text_size(c, x, y, color, text, columns, 8, 16);
}

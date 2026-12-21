/* KallistiOS: read-only diagnostics sampled from the application thread. */
#include <dc/kui_inspector.h>
#include "layout.h"
#include <dc/maple.h>
#include <dc/maple/controller.h>
#include <dc/maple/mouse.h>
#include <dc/maple/keyboard.h>
#include <kos/fiber.h>
#include <kos/irq.h>
#include <kos/fiber_service.h>
#include <kos/timer.h>
#include <kos/thread.h>
#include <kos/version.h>
#include <kos/vm_process.h>
#pragma weak vm_process_snapshot
#include <sys/fenv.h>
#include <errno.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>

enum {
    PAGES, ASSET, PREVIEW, CHART, HEADING, ROW,
    THREADS = ROW+6, THREAD_PAGE, FIBER_PAGE, THREAD_LABEL, FIBER_LABEL,
    MIP, BANK, ZOOM, PAN_X, PAN_Y, ASSET_LABEL, MIP_LABEL, BANK_LABEL,
    ZOOM_LABEL, X_LABEL, Y_LABEL, PORT, UNIT, PORT_LABEL, UNIT_LABEL, RESET, HOLD
};
_Static_assert(HOLD+1 == sizeof(((kui_inspector_t *)0)->controls)/sizeof(kui_control_t),
               "Inspector controls must match their backing storage");
static const char *const pages[] = {"System", "Frame time", "Textures", "Maple", "Markers", "Threads", "Heap"};

static uint8_t bar(unsigned usec) {
    return usec >= 33333 ? 255 : (uint8_t)((usec*255+33332)/33333);
}

void kui_inspector_mark(kui_inspector_t *p, const char *name, unsigned usec, uint32_t color) {
    p->marker = name;
    kui_plot_push(&p->markers, bar(usec), color);
}

static void paint_texture(conio_canvas_t *canvas, conio_rect_t r, void *data);

int kui_inspector_init(kui_inspector_t *p, const kui_asset_t *assets, unsigned count) {
    if(!p || count > 32768 || (count && !assets)) {
        errno = EINVAL;
        return -1;
    }
    for(unsigned i = 0; i < count; ++i) {
        if(!assets[i].name || !assets[i].image || !assets[i].image->width ||
           !assets[i].image->height || assets[i].image->width > 1024 ||
           assets[i].image->height > 1024) {
            errno = EINVAL;
            return -1;
        }
    }
    *p = (kui_inspector_t){.assets=assets, .count=count, .last_asset=-1};
    p->window = (kui_window_t){.title="KUI   /   Inspector", .closable=true,
        .resizable=true, .rect={72,90,496,288}, .controls=p->controls, .count=sizeof(p->controls)/sizeof(p->controls[0])};
    p->controls[PAGES] = (kui_control_t){KUI_LIST,{12,12,122,120}, .items=pages,.count=sizeof(pages)/sizeof(*pages)};
    p->controls[ASSET] = (kui_control_t){KUI_SPIN,{62,138,72,24}, .hidden=true,
        .max=count > 1 ? (int)count-1 : 1, .disabled=count<2};
    p->controls[PREVIEW] = (kui_control_t){KUI_CUSTOM,{148,106,208,144},
        .paint=paint_texture, .data=p, .anchors=KUI_STRETCH_X|KUI_STRETCH_Y,
        .hidden=true, .image=count ? assets[0].image : NULL};
    static const char *const labels[] = {"Asset","Mip","Bank","Zoom","Pan X %","Pan Y %"};
    for(int i=0; i<6; ++i) {
        int x = i<4 ? 12 : 372;
        int y = i<4 ? 138+29*i : 108+54*(i-4);
        p->controls[ASSET_LABEL+i] = (kui_control_t){KUI_LABEL,{x,y,i<4 ? 48 : 100,22},
            labels[i], .hidden=true, .anchors=i<4 ? 0 : KUI_ANCHOR_RIGHT};
        if(i) p->controls[MIP+i-1] = (kui_control_t){KUI_SPIN,
            {i<4 ? 62 : x,i<4 ? y : y+22,i<4 ? 72 : 100,24},.hidden=true,
            .max=i<4 ? 1 : 100, .step=i<4 ? 1 : 5, .anchors=i<4 ? 0 : KUI_ANCHOR_RIGHT};
    }
    p->controls[ZOOM].value = p->controls[ZOOM].min = 1;
    p->controls[ZOOM].max = 16;
    p->controls[PORT] = (kui_control_t){KUI_SPIN,{12,164,122,24},.max=MAPLE_PORT_COUNT,.hidden=true};
    p->controls[UNIT] = (kui_control_t){KUI_SPIN,{12,218,122,24},.max=MAPLE_UNIT_COUNT-1,.hidden=true};
    p->controls[PORT_LABEL] = (kui_control_t){KUI_LABEL,{12,142,122,20},"Port (0 auto)",.hidden=true};
    p->controls[UNIT_LABEL] = (kui_control_t){KUI_LABEL,{12,196,122,20},"Unit",.hidden=true};
    p->controls[RESET] = (kui_control_t){KUI_CHECK,{12,150,122,24},"Checkpoint",.hidden=true};
    p->controls[HOLD] = (kui_control_t){KUI_CHECK,{12,184,122,24},"Hold",.hidden=true};
    p->controls[CHART] = (kui_control_t){KUI_PLOT,{148,176,332,70},
        .hidden=true, .plot=&p->timing};
    p->controls[HEADING] = (kui_control_t){KUI_LABEL,{148,10,332,20},.color=0xff64eed1};
    for(int i = 0; i < 6; ++i)
        p->controls[ROW+i] = (kui_control_t){KUI_LABEL,{148,38+22*i,332,20},.text=p->text[i]};
    for(int i = 0; i < 5; ++i) p->thread_lines[i] = p->thread_text[i];
    p->controls[THREADS] = (kui_control_t){KUI_LIST,{148,12,332,100},
        .items=p->thread_lines, .count=1, .hidden=true};
    p->controls[THREAD_PAGE] = (kui_control_t){KUI_SPIN,{12,162,122,22},
        .min=1, .max=2, .value=1, .hidden=true};
    p->controls[FIBER_PAGE] = p->controls[THREAD_PAGE];
    p->controls[FIBER_PAGE].rect.y = 216;
    p->controls[THREAD_LABEL] = (kui_control_t){KUI_LABEL,{12,140,122,18},
        .text="Thread page", .hidden=true};
    p->controls[FIBER_LABEL] = (kui_control_t){KUI_LABEL,{12,194,122,18},
        .text="Fiber page", .hidden=true};
    return 0;
}

int kui_inspector_show(kui_context_t *ui, kui_inspector_t *p, kui_page_t page) {
    if((unsigned)page > KUI_HEAP) {
        errno = EINVAL;
        return -1;
    }
    if(kui_show(ui, &p->window)) return -1;
    if(p->window.state == KUI_MINIMIZED) kui_window_state(ui, &p->window, KUI_NORMAL);
    p->controls[PAGES].value = page;
    p->controls[PAGES].first = page == KUI_HEAP ? 1 : 0;
    if(page == KUI_THREADS) {
        p->thread_page = p->selected_tid = 0;
        p->controls[THREAD_PAGE].value = 1;
    }
    p->window.focus = &p->controls[PAGES];
    return 0;
}

#define LINE(i, ...) snprintf(p->text[i], sizeof(p->text[i]), __VA_ARGS__)

static void texture_page(kui_inspector_t *p) {
    kui_control_t *c = p->controls;
    const kui_asset_t *asset = &p->assets[c[ASSET].value];
    const conio_image_t *im = asset->image;
    const pvr_txr_surface_t *s = &im->surface;
    int banks = s->format == PVR_TXR_SURFACE_PAL4BPP ? 64 :
                s->format == PVR_TXR_SURFACE_PAL8BPP ? 4 : 1;
    if(p->last_asset != c[ASSET].value || c[MIP].value >= s->mip_levels ||
       c[BANK].value >= banks) {
        p->last_asset = c[ASSET].value;
        c[MIP].value = 0;
        c[BANK].value = im->palette < (unsigned)banks ? im->palette : 0;
        c[ZOOM].value = 1;
        c[PAN_X].value = c[PAN_Y].value = 50;
    }
    c[BANK].disabled = banks == 1;
    c[BANK].max = banks == 1 ? 1 : banks-1;
    c[MIP].disabled = s->mip_levels < 2;
    c[MIP].max = s->mip_levels < 2 ? 1 : s->mip_levels-1;
    c[PREVIEW].image = im;
    pvr_txr_level_info_t level;
    LINE(0, "%.40s", asset->name);
    if(pvr_txr_surface_get_level(s,c[MIP].value,&level)) {
        LINE(1, "Missing surface metadata");
        c[PREVIEW].image = NULL;
        return;
    }
    LINE(1, "%lu x %lu   %lu bytes   +%lu", (unsigned long)level.width,
         (unsigned long)level.height, (unsigned long)level.byte_size, (unsigned long)level.offset);
    LINE(2, "PVR %08lx    %u level%s", (unsigned long)im->format, s->mip_levels,
         s->mip_levels == 1 ? "" : "s");
    if(level.width < 8 || level.height < 8)
        c[PREVIEW].image = NULL;
    else if(c[MIP].value || (unsigned)c[BANK].value != im->palette)
        c[PREVIEW].image = conio_image_view(&p->view,im,c[MIP].value,c[BANK].value) ?
                           NULL : &p->view;
}

static void paint_texture(conio_canvas_t *canvas, conio_rect_t r, void *data) {
    kui_inspector_t *p = data;
    kui_control_t *c = p->controls;
    const kui_asset_t *asset = &p->assets[c[ASSET].value];
    const conio_image_t *im = c[PREVIEW].image;
    unsigned bank = c[BANK].value;
    conio_box(canvas,r,0xff102034);
    if(p->palette && !c[BANK].disabled) {
        int entries = c[BANK].max == 63 ? 16 : 256;
        int cell = entries == 16 ? 10 : 3;
        for(int i=0; i<entries; ++i)
            conio_box(canvas,(conio_rect_t){r.x+i%16*cell,r.y+r.h-(entries/16-i/16)*cell,
                      cell,cell},p->palette[bank*entries+i] | 0xff000000);
        r.h -= entries/16*cell+4;
        conio_clip(canvas,intersect(conio_get_clip(canvas),r));
    }
    int w = im ? im->width : 1, h = im ? im->height : 1;
    int width = r.w*h < r.h*w ? r.w : r.h*w/h;
    int height = r.w*h < r.h*w ? r.w*h/w : r.h;
    /* A minified chain can sample a lower mip. Pan across the native
       dimensions when the requested level is larger than its viewport. */
    if(im && im->surface.mipmapped && (width < w || height < h)) {
        width = w;
        height = h;
    }
    width = (width ? width : 1)*c[ZOOM].value;
    height = (height ? height : 1)*c[ZOOM].value;
    int x = r.x+(r.w-width)*c[PAN_X].value/100;
    int y = r.y+(r.h-height)*c[PAN_Y].value/100;
    if(im) conio_image_draw(canvas,(conio_rect_t){x,y,width,height},im,false);
    else {
        uint32_t pixels[16];
        unsigned side = asset->image->width >> c[MIP].value;
        if(side && side <= 4 && p->tiny_mip &&
           !p->tiny_mip(asset,c[MIP].value,bank,pixels)) {
            for(int j=0; j<(int)side; ++j)
                for(int i=0; i<(int)side; ++i)
                    conio_box(canvas,(conio_rect_t){x+i*width/(int)side,y+j*height/(int)side,
                        (width+side-1)/side,(height+side-1)/side},pixels[j*side+i]);
        }
        else conio_text(canvas,r.x+6,r.y+6,0xffe2eaff,"Metadata only",18);
    }
}

static void heap_page(kui_inspector_t *p) {
    if(p->controls[RESET].value) {
        p->controls[RESET].value = p->controls[HOLD].value = 0;
        p->have_baseline = false;
        p->heap = (kui_plot_t){0};
    }
    if(p->have_baseline && p->controls[HOLD].value) return;
    struct mallinfo info = mallinfo();
    int used = info.uordblks;
    if(!p->have_baseline) {
        p->baseline = p->peak = used;
        p->have_baseline = true;
    }
    if(used > p->peak) p->peak = used;
    LINE(0,"In use      %d B",used);
    LINE(1,"Free        %d B   %d chunks",info.fordblks,info.ordblks);
    LINE(2,"Arena       %d B",info.arena);
    LINE(3,"Peak seen   %d B",p->peak);
    LINE(4,"Change      %+d B",used-p->baseline);
    LINE(5,"Arena utilization");
    kui_plot_push(&p->heap,info.arena ? (uint64_t)used*255/info.arena : 0,0);
}

static void peripherals(kui_inspector_t *p) {
    cont_snapshot_t pad;
    kbd_info_t kb;
    mouse_snapshot_t mouse;
    maple_device_t *d = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
    int port = p->controls[PORT].value;
    int unit = p->controls[UNIT].value;
    p->controls[UNIT].disabled = !port;
    if(port) {
        d = maple_enum_dev(port-1,unit);
        if(!d) {
            LINE(0, "%c%d   Empty slot", 'A'+port-1,unit);
            return;
        }
        LINE(0, "%c%d   %.30s", 'A'+port-1,unit,d->info.product_name);
        LINE(1, "Functions   %08lx", (unsigned long)d->info.functions);
        if((d->info.functions & MAPLE_FUNC_CONTROLLER) && !cont_get_snapshot(d,&pad)) {
            LINE(2, "Buttons %08lx    L %d R %d", (unsigned long)pad.state.buttons,
                 pad.state.ltrig,pad.state.rtrig);
            LINE(3, "Stick X %d Y %d",pad.state.joyx,pad.state.joyy);
        }
        if((d->info.functions & MAPLE_FUNC_KEYBOARD) && !kbd_get_info(d,&kb))
            LINE(2, "Keyboard region %d",kb.region);
        if((d->info.functions & MAPLE_FUNC_MOUSE) && !mouse_get_snapshot(d,&mouse))
            LINE(2, "Mouse %02x   X %d Y %d Z %d", (unsigned)mouse.state.buttons,
                 mouse.state.dx,mouse.state.dy,mouse.state.dz);
        if(d->info.functions & MAPLE_FUNC_LCD) LINE(4, "LCD test available");
        if(d->info.functions & MAPLE_FUNC_PURUPURU) LINE(5, "Rumble test available");
        return;
    }
    LINE(0, "Attached devices   %d", maple_enum_count());
    if(d && !cont_get_snapshot(d, &pad)) {
        LINE(1, "Pad   %08lx   L %3d   R %3d", (unsigned long)pad.state.buttons,
             pad.state.ltrig, pad.state.rtrig);
        LINE(2, "Stick X %4d    Y %4d", pad.state.joyx, pad.state.joyy);
    }
    else LINE(1, "Pad disconnected");
    d = maple_enum_type(0, MAPLE_FUNC_KEYBOARD);
    if(d && !kbd_get_info(d, &kb)) LINE(3, "Keyboard region    %d", kb.region);
    else LINE(3, "Keyboard disconnected");
    d = maple_enum_type(0, MAPLE_FUNC_MOUSE);
    if(d && !mouse_get_snapshot(d, &mouse)) {
        LINE(4, "Mouse %02x   Wheel %d", (unsigned)mouse.state.buttons, mouse.state.dz);
        LINE(5, "Delta X %4d    Y %4d", mouse.state.dx, mouse.state.dy);
    }
    else LINE(4, "Mouse disconnected");
}

/* Only copy small records under the scheduler mask. Formatting and drawing
   never run with thread pointers or the scheduler locked. */
typedef struct thread_row {
    int tid, priority;
    kthread_state_t state;
    bool executor;
    vm_process_info_t process;
    char label[21];
} thread_row_t;

typedef struct thread_scan {
    int skip, used;
    thread_row_t rows[6];
} thread_scan_t;

static int copy_thread(kthread_t *thread, void *data) {
    thread_scan_t *scan = data;
    if(scan->skip) {
        --scan->skip;
        return 0;
    }
    thread_row_t *row = &scan->rows[scan->used++];
    row->tid = thread->tid;
    row->priority = thread->prio;
    row->state = thread->state;
    row->executor = (thread->flags & THD_SERVICE_EXECUTOR) != 0;
    if(vm_process_snapshot && vm_process_snapshot(row->tid, &row->process) == 1)
        memcpy(row->label, row->process.name, sizeof(row->label)-1);
    else
        memcpy(row->label, thread->label, sizeof(row->label)-1);
    return scan->used == 6;
}

static void pager(kui_control_t *control, int page, bool more) {
    control->value = page;
    control->disabled = page == 1 && !more;
    control->max = control->disabled ? 2 : page+(more && page < 32767);
}

static void service_page(kui_inspector_t *p, const thread_row_t *thread, int part) {
    static const char *const states[] = {
        "created", "waiting", "ready", "running", "done", "failed", "stopped"
    };
    fiber_service_info_t services[5];
    int count = fiber_service_snapshot(thread->tid, (part-1)*4, services, 5);
    if(count == 0 && part > 1) {
        part = 1;
        count = fiber_service_snapshot(thread->tid, 0, services, 5);
    }
    pager(&p->controls[FIBER_PAGE], part, count > 4);
    LINE(0, "Service Executor  #%d   Priority %d", thread->tid, thread->priority);
    if(count < 0) {
        LINE(1, "Executor retired");
        return;
    }
    LINE(1, "Dispatch     Wait / work     Mailbox");
    uint64_t now = timer_ms_gettime64();
    for(int i = 0; i < count && i < 4; ++i) {
        const fiber_service_info_t *s = &services[i];
        const char *state = states[s->state];
        char detail[16] = "";
        if(s->state == FIBER_SERVICE_WAITING) {
            if(s->sync_wait) state = "sync";
            else if(s->deadline_ms) {
                state = "timer";
                uint64_t ms = s->deadline_ms > now ? s->deadline_ms-now : 0;
                snprintf(detail, sizeof(detail), "%lums", (unsigned long)(ms > UINT32_MAX ? UINT32_MAX : ms));
            }
            else state = "wake";
        }
        if(s->stop_requested) strcpy(detail, "stop");
        else if(s->wake_pending) strcpy(detail, "pending");
        char queue[14] = "-";
        if(s->capacity)
            snprintf(queue, sizeof(queue), "%lu/%lu", (unsigned long)s->queued,
                     (unsigned long)s->capacity);
        LINE(i+2, "S%02d %-8s %-14s %s", (part-1)*4+i+1, state, detail, queue);
    }
}

static void thread_page(kui_inspector_t *p) {
    static const char *const states[] = {"zombie","run","ready","wait","poll","done"};
    static const char *const fiber_states[] = {"invalid","ready","current","done","waiting"};
    kui_control_t *list = &p->controls[THREADS];
    int page = p->controls[THREAD_PAGE].value;
    int wanted = page == p->thread_page ? p->thread_ids[list->value] : 0;
    thread_scan_t scan = {.skip=(page-1)*5};
    {
        irq_disable_scoped();
        thd_each(copy_thread, &scan);
    }
    if(!scan.used) {
        pager(&p->controls[THREAD_PAGE], 1, true);
        list->count = 1;
        list->value = list->first = 0;
        p->thread_ids[0] = 0;
        p->thread_text[0][0] = 0;
        LINE(0, "Thread list changed");
        return;
    }
    p->thread_page = page;
    pager(&p->controls[THREAD_PAGE], page, scan.used > 5);
    list->count = scan.used > 5 ? 5 : scan.used;
    list->value = 0;
    for(int i = 0; i < list->count; ++i) {
        const thread_row_t *row = &scan.rows[i];
        if(row->tid == wanted) list->value = i;
        p->thread_ids[i] = row->tid;
        snprintf(p->thread_text[i], sizeof(p->thread_text[i]), "%-4s %4d %-6s %.20s",
                 row->process.asid ? "PROC" : row->executor ? "EXEC" : "THD",
                 row->tid, states[row->state], row->label);
    }
    const thread_row_t *selected = &scan.rows[list->value];
    int tid = selected->tid;
    int part = p->selected_tid == tid ? p->controls[FIBER_PAGE].value : 1;
    p->selected_tid = tid;
    if(selected->process.asid) {
        const vm_process_info_t *proc = &selected->process;
        pager(&p->controls[FIBER_PAGE], 1, false);
        LINE(0, "User process #%lu   Thread #%d", proc->pid, tid);
        LINE(1, "ASID %lu   %lu private pages", proc->asid, proc->pages);
        LINE(2, "%.31s", proc->name);
        if(proc->demand_pages) {
            LINE(3, "%lu demand pages   %lu/%lu frames", proc->demand_pages,
                 proc->resident_pages, proc->frame_limit);
            LINE(4, "Loads %llu   Evictions %llu", (unsigned long long)proc->page_loads,
                 (unsigned long long)proc->page_evictions);
            LINE(5, "Writebacks %llu", (unsigned long long)proc->page_writes);
        }
        return;
    }
    if(selected->executor) {
        service_page(p, selected, part);
        return;
    }
    kfiber_info_t fibers[6];
    int n = fiber_snapshot(tid, (part-1)*5, fibers, 6);
    if(n == 0 && part > 1) {
        part = 1;
        n = fiber_snapshot(tid, 0, fibers, 6);
    }
    pager(&p->controls[FIBER_PAGE], part, n > 5);
    LINE(0, "Thread  #%d   Priority %d", tid, selected->priority);
    if(n <= 0) {
        LINE(1, "%s", n < 0 ? "Thread exited" : "No attached fibers");
        return;
    }
    for(int i = 0; i < n && i < 5; ++i) {
        int index = (part-1)*5+i;
        const char *kind = index ? "Fiber" : "Main";
        LINE(i+1, "%-8s %2d  %-8s  %5lu B", kind, index,
             fiber_states[fibers[i].state], (unsigned long)fibers[i].stack_size);
    }
}

static void duration(char *line, size_t size, const char *name, uint64_t ns) {
    if(ns == UINT64_MAX)
        snprintf(line, size, "%-14s unavailable", name);
    else
        snprintf(line, size, "%-14s %llu us", name, (unsigned long long)(ns/1000));
}

void kui_inspector_update(kui_inspector_t *p) {
    int saved_errno = errno;
    pvr_stats_t stats;
    bool ready = pvr_get_stats(&stats) == 0;
    if(ready && stats.frame_last_time != UINT64_MAX)
        kui_plot_push(&p->timing, stats.frame_last_time >= 33333000 ? 255 :
                      bar(stats.frame_last_time/1000),
                      stats.frame_last_time > 17000000 ? 0xffffb65d : 0);
    kui_page_t page = p->controls[PAGES].value;
    bool preview = page == KUI_TEXTURES && p->count;
    p->controls[ASSET].hidden = p->controls[PREVIEW].hidden = !preview;
    for(unsigned i=MIP; i<=Y_LABEL; ++i) p->controls[i].hidden = !preview;
    for(unsigned i=PORT; i<=UNIT_LABEL; ++i) p->controls[i].hidden = page != KUI_PERIPHERALS;
    p->controls[RESET].hidden = p->controls[HOLD].hidden = page != KUI_HEAP;
    p->controls[CHART].hidden = page != KUI_TIMING && page != KUI_MARKERS && page != KUI_HEAP;
    p->controls[CHART].plot = page == KUI_TIMING ? &p->timing : &p->markers;
    p->controls[HEADING].text = pages[page];
    if(page == KUI_HEAP) p->controls[CHART].plot = &p->heap;
    else p->controls[HOLD].value = 0;
    if(!p->controls[HOLD].value)
        for(int i = 0; i < 6; ++i) p->text[i][0] = 0;
    bool threads = page == KUI_THREADS;
    p->controls[HEADING].hidden = threads;
    for(unsigned i = THREADS; i <= FIBER_LABEL; ++i) p->controls[i].hidden = !threads;
    for(int i = 0; i < 6; ++i) {
        p->controls[ROW+i].rect.y = (threads ? 118 : 38)+22*i;
        p->controls[ROW+i].color = threads && !i ? 0xff64eed1 : 0;
    }
    switch(page) {
        case KUI_HEAP:
            heap_page(p);
            break;
        case KUI_THREADS:
            thread_page(p);
            break;
        case KUI_SYSTEM:
            LINE(0, "KallistiOS " KOS_VERSION_STRING);
            LINE(1, "Thread   %.30s", thd_get_label(thd_get_current()));
            LINE(2, "Free VRAM   %lu KiB", (unsigned long)(pvr_mem_available()/1024));
            LINE(3, "FPU flags %02x    Traps %02x", fetestexcept(FE_ALL_EXCEPT), fegetexcept());
            if(ready) {
                LINE(4, "Frames      %lu", (unsigned long)stats.frame_count);
                LINE(5, "VBlanks     %lu", (unsigned long)stats.vbl_count);
            }
            break;
        case KUI_TIMING:
            if(!ready) {
                LINE(0, "Waiting for PVR statistics");
                break;
            }
            duration(p->text[0], sizeof(p->text[0]), "Frame", stats.frame_last_time);
            duration(p->text[1], sizeof(p->text[1]), "Registration", stats.reg_last_time);
            duration(p->text[2], sizeof(p->text[2]), "Render", stats.rnd_last_time);
            if(pvr_vertex_dma_enabled())
                duration(p->text[3], sizeof(p->text[3]), "DMA fill", stats.buf_last_time);
            else LINE(3, "Submission     Direct");
            if(stats.vtx_buffer_used)
                LINE(4, "Vertices       %lu bytes", (unsigned long)stats.vtx_buffer_used);
            else LINE(4, "Vertices       unavailable");
            LINE(5, "0 - 33 ms       Amber over 17 ms");
            break;
        case KUI_TEXTURES:
            if(preview) texture_page(p);
            else LINE(0, "No textures registered");
            break;
        case KUI_PERIPHERALS:
            peripherals(p);
            break;
        case KUI_MARKERS: {
            kfiber_t *current = fiber_current();
            if(current) LINE(0, "Current fiber   %p", (void *)current);
            else LINE(0, "No current KOS fiber");
            LINE(1, "Thread   %.30s", thd_get_label(thd_get_current()));
            LINE(2, "Last marker   %.26s", p->marker ? p->marker : "None");
            LINE(5, "Application samples   0 - 33 ms");
            break;
        }
    }
    errno = saved_errno;
}

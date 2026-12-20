/* KallistiOS: a live signal inspector using Conio, KOSH and KUI.
   The application owns the controls, command data, input and PVR scene. */
#include <kos.h>
#include <kos/fiber_service.h>
#include <stdatomic.h>
#include <dc/kui_kosh.h>
#include <dc/kui_dialog.h>
#include <dc/kui_inspector.h>
#include <dc/kui_timeline.h>
#include <kosh/debug.h>
#include <conio/conio.h>
#include <conio/maple.h>
#include <dc/sh4zam.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

KOS_INIT_FLAGS(INIT_DEFAULT);

static kui_context_t ui;
static kosh_console_t *shell;
static conio_canvas_t *canvas;
static conio_edit_t label = {.text="Channel 01", .cursor=10};
static const char *const shapes[] = {"Sine", "Pulse", "Triangle", "Harmonic"};
static const char *const presets[] = {"Mint", "Amber", "Ice", "Orchid", "Coral"};
static uint32_t colors[] = {0xff64eed1,0xffffb65d,0xff75bdff,0xffc69cff,0xffff887a};

enum { SPEED_LABEL, SPEED, RATE, FREEZE, GRID, RESET, TERMINAL, TOOLS };
static char rate[12];
static kui_control_t motion[] = {
    [SPEED_LABEL] = {KUI_LABEL, {14,10,80,20}, .text="Rate"},
    [SPEED] = {KUI_SLIDER, {14,34,258,22}, .value=4, .min=1, .max=12},
    [RATE] = {KUI_LABEL, {210,10,62,20}, .text=rate},
    [FREEZE] = {KUI_CHECK, {14,68,124,22}, .text="Freeze"},
    [GRID] = {KUI_CHECK, {146,68,126,22}, .text="Show grid", .value=1},
    [RESET] = {KUI_BUTTON, {14,108,76,30}, .text="Reset"},
    [TERMINAL] = {KUI_BUTTON, {188,108,84,30}, .text="KOSH  ~"},
    [TOOLS] = {KUI_BUTTON, {98,108,82,30}, .text="Tools"}
};
enum { SHAPE, NAME, PALETTE, SWATCH };
static kui_control_t signal_controls[] = {
    [SHAPE] = {KUI_LIST, {14,14,126,80}, .items=shapes, .count=4},
    [NAME] = {KUI_EDIT, {14,108,258,30}, .edit=&label},
    [PALETTE] = {KUI_BUTTON, {154,62,118,32}, .text="Color..."},
    [SWATCH] = {KUI_SWATCH, {154,14,118,40}}
};
static kui_control_t picker[] = {
    {KUI_MENU, {12,10,168,100}, .items=presets, .count=5}
};
static kui_window_t settings = {
    .title="Transport", .rect={24,226,286,180},
    .controls=motion, .count=sizeof(motion)/sizeof(*motion)
};
static kui_window_t signal_window = {
    .title="Signal", .rect={330,226,286,180},
    .controls=signal_controls, .count=sizeof(signal_controls)/sizeof(*signal_controls)
};
static kui_window_t palette = {
    .title="Trace color", .rect={224,158,192,148}, .controls=picker,
    .count=1, .closable=true, .modal=true
};

static conio_maple_t devices;
static kui_inspector_t inspector;
static kui_dialog_t dialog;
static pvr_txr_surface_t surface;
static conio_image_t image;
static pvr_txr_surface_t indexed;
static conio_image_t indices;
static uint32_t banks[1024];
static const kui_asset_t assets[] = {{"Phase grid", &image},{"Index ramp", &indices}};
static kosh_debug_t debug;
static struct capture {
    kos_trace_t trace;
    kos_trace_event_t events[512];
    kui_timeline_t view;
} *capture;

static const char *const pages[] = {"System","Timing","Textures","Maple","Markers","Threads","Heap"};
static kui_control_t page_choice = {
    KUI_MENU, {12,12,144,140}, .items=pages, .count=7
};
static kui_window_t page_menu = {
    .title="Inspector", .rect={0,0,168,190}, .controls=&page_choice,
    .count=1, .closable=true, .modal=true
};
static kui_window_t *const branches[] = {&page_menu,NULL,NULL,NULL};
static const char *const tools[] = {"Inspector", "Edit ARGB", "Properties", "Reset..."};
static kui_control_t choices = {
    KUI_MENU, {12,12,168,80}, .items=tools, .count=4, .submenus=branches
};
static kui_window_t menu = {
    .title="Tools", .rect={224,158,192,130}, .controls=&choices,
    .count=1, .closable=true, .modal=true
};
static int tool;
static float phase;
static int color;
static void reset_signal(void) {
    motion[SPEED].value = 4;
    motion[FREEZE].value = 0;
    motion[GRID].value = 1;
    signal_controls[SHAPE].value = color = 0;
    conio_edit_set(&label, "Channel 01");
    phase = 0;
}

static int open_tool(int which) {
    int rc;
    kui_property_t props[] = {
        {"Rate",motion[SPEED].value,1,12,1},
        {"Waveform",signal_controls[SHAPE].value,0,3,1},
        {"Mouse speed %",devices.speed ? devices.speed : 100,25,400,25}
    };
    switch(which) {
        case 0: return kui_inspector_show(&ui, &inspector, KUI_SYSTEM);
        case 1: rc = kui_color_picker(&ui, &dialog, "Trace color", colors[color]); break;
        case 2: rc = kui_properties(&ui, &dialog, "Signal properties", props, 3); break;
        default: rc = kui_confirm(&ui, &dialog, "Reset", "Reset signal settings?", "Reset", NULL);
    }
    if(!rc) tool = which;
    return rc;
}

/* Optional sample services. Only the main thread touches the console or UI. */
typedef struct pulse {
    unsigned period;
    atomic_uint ticks;
    _Alignas(32) unsigned char stack[4096];
} pulse_t;
static pulse_t *pulses;
static fiber_service_executor_t *workers;

static void count_pulses(fiber_service_t *service, void *data) {
    pulse_t *pulse = data;
    do {
        atomic_fetch_add_explicit(&pulse->ticks, 1, memory_order_relaxed);
    } while(!fiber_service_wait(service, timer_ms_gettime64()+pulse->period));
}

static int stop_workers(void) {
    if(workers && fiber_service_executor_destroy(workers)) return -1;
    workers = NULL;
    free(pulses);
    pulses = NULL;
    return 0;
}

static int start_workers(void) {
    kthread_attr_t attr = {.label="Signal workers"};
    if(workers) return 0;
    pulses = aligned_alloc(32, 2*sizeof(*pulses));
    if(!pulses) return -1;
    workers = fiber_service_executor_create();
    if(!workers) goto fail;
    for(int i = 0; i < 2; ++i) {
        pulse_t *pulse = &pulses[i];
        pulse->period = i ? 1000 : 250;
        atomic_init(&pulse->ticks, 0);
        fiber_service_t *service = fiber_service_add(workers, pulse->stack,
            sizeof(pulse->stack), count_pulses, pulse);
        if(!service || fiber_service_wake(service)) goto fail;
    }
    if(!fiber_service_executor_start(workers, &attr)) return 0;
fail:
    {
        int error = errno;
        if(!stop_workers()) errno = error;
        return -1;
    }
}

static int stop_trace(void) {
    if(!capture) return 0;
    kui_dismiss(&ui,&capture->view.window);
    if(kos_trace_stop(&capture->trace)) return -1;
    free(capture);
    capture = NULL;
    return 0;
}

static int trace_command(const char *op) {
    if(!strcmp(op,"off")) return stop_trace();
    if(strcmp(op,"on") && strcmp(op,"show")) { errno = EINVAL; return -1; }
    bool fresh = !capture;
    if(fresh) {
        if(strcmp(op,"on")) { errno = ENOENT; return -1; }
        capture = calloc(1,sizeof(*capture));
        if(!capture) return -1;
        if(kos_trace_start(&capture->trace,capture->events,512)) {
            free(capture);
            capture = NULL;
            return -1;
        }
        kui_timeline_init(&capture->view,&capture->trace);
    }
    if(kui_show(&ui,&capture->view.window)) {
        if(fresh) stop_trace();
        return -1;
    }
    kui_kosh_show(&ui,shell,false);
    return 0;
}

static int command(kosh_context_t *ctx, int argc, const char *const argv[], void *data) {
    (void)ctx;
    (void)data;
    if(!strcmp(argv[0],"trace") && argc == 2) return trace_command(argv[1]);
    if(!strcmp(argv[0], "workers") && argc == 2) {
        if(!strcmp(argv[1], "off")) return stop_workers();
        if(strcmp(argv[1], "on")) { errno = EINVAL; return -1; }
        if(start_workers() || kui_inspector_show(&ui, &inspector, KUI_THREADS)) return -1;
        kui_kosh_show(&ui, shell, false);
        return 0;
    }
    if(!strcmp(argv[0], "inspect") && argc <= 2) {
        static const char *const pages[] = {"system","timing","textures","maple","markers","threads","heap"};
        unsigned i = 0;
        if(argc == 2) while(i < sizeof(pages)/sizeof(pages[0]) && strcmp(pages[i], argv[1])) ++i;
        if(argc == 2 && !strcmp(argv[1], "fibers")) i = KUI_THREADS;
        if(kui_inspector_show(&ui, &inspector, i)) return -1;
        kui_kosh_show(&ui, shell, false);
        return 0;
    }
    if(!strcmp(argv[0], "speed") && argc == 2) {
        char *end;
        long speed = strtol(argv[1], &end, 10);
        if(*end || speed < 1 || speed > 12) { errno = ERANGE; return -1; }
        motion[SPEED].value = (int)speed;
    }
    else if(!strcmp(argv[0], "name") && argc == 2) conio_edit_set(&label, argv[1]);
    else if(!strcmp(argv[0], "freeze") && argc == 1) motion[FREEZE].value ^= 1;
    else if(!strcmp(argv[0], "reset") && argc == 1) reset_signal();
    else if(strcmp(argv[0], "status") || argc != 1) { errno = EINVAL; return -1; }
    if(workers && !strcmp(argv[0], "status"))
        kosh_console_printf(shell, "Worker ticks   250 ms %u    1 s %u\n",
                            atomic_load(&pulses[0].ticks), atomic_load(&pulses[1].ticks));
    kosh_console_printf(shell, "%s / %s / rate %d / %s\n", label.text,
        shapes[signal_controls[SHAPE].value], motion[SPEED].value,
        motion[FREEZE].value ? "held" : "running");
    return 0;
}

static void toggle(void) {
    kui_kosh_show(&ui, shell, !kosh_console_open(shell));
}

static void action(kui_event_t e) {
    if(e.window == &dialog.window) {
        if(kui_dialog_event(&ui, &dialog, e) == KUI_ACCEPTED) {
            if(tool == 1) colors[color] = kui_dialog_color(&dialog);
            else if(tool == 2) {
                motion[SPEED].value = kui_dialog_value(&dialog, 0);
                signal_controls[SHAPE].value = kui_dialog_value(&dialog, 1);
                devices.speed = kui_dialog_value(&dialog, 2);
            }
            else reset_signal();
        }
        return;
    }
    if(e.action != KUI_ACTIVATE) return;
    if(e.control == &motion[TOOLS]) kui_show(&ui, &menu);
    if(e.control == &page_choice) {
        kui_dismiss(&ui,&menu);
        kui_inspector_show(&ui,&inspector,page_choice.value);
    }
    if(e.control == &choices) {
        kui_dismiss(&ui, &menu);
        open_tool(choices.value);
    }
    if(e.control == &motion[RESET]) reset_signal();
    if(e.control == &motion[TERMINAL]) toggle();
    if(e.control == &signal_controls[PALETTE]) {
        picker->value = color;
        kui_show(&ui, &palette);
    }
    if(e.control == picker) {
        color = picker->value;
        kui_dismiss(&ui, &palette);
    }
}

static void key(int k) {
    if(k == CONIO_KEY_F1 && !kosh_console_open(shell)) open_tool(0);
    else action(kui_kosh_key(&ui, shell, k));
}

static bool poll_input(void) {
    static uint32_t previous;
    conio_maple_frame_t input;
    cont_snapshot_t pad;
    maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
    int dx = 0, dy = 0;
    uint32_t held = 0;
    bool pad_ready = dev && cont_get_snapshot(dev, &pad) == 0;
    if(pad_ready) {
        held = pad.state.buttons;
        dx = pad.state.joyx/18;
        dy = pad.state.joyy/18;
    }
    uint32_t tap = held & ~previous;
    if(tap & CONT_START) return false;
    conio_maple_poll(&devices, &input);
    if(input.cancel || (!pad_ready && (previous & CONT_A))) kui_cancel(&ui);
    previous = held;
    for(unsigned i = 0; i < input.count; ++i) {
        if(input.keys[i] == CONIO_KEY_F12) return false;
        key(input.keys[i]);
    }
    bool press = input.down || (held & CONT_A);
    dx += input.dx;
    dy += input.dy;
    if(tap & CONT_Y) toggle();
    if(input.back || (tap & CONT_B)) key(CONIO_KEY_ESCAPE);
    if(tap & CONT_DPAD_UP) key(CONIO_KEY_UP);
    if(tap & CONT_DPAD_DOWN) key(CONIO_KEY_DOWN);
    if(tap & CONT_DPAD_LEFT) key(CONIO_KEY_LEFT);
    if(tap & CONT_DPAD_RIGHT) key(CONIO_KEY_RIGHT);
    bool console = kosh_console_open(shell);
    action(kui_kosh_pointer(&ui, shell, ui.x+dx, ui.y+dy, press, input.wheel));
    if(console) {
        if(tap & CONT_X) kosh_console_run(shell, "freeze");
        if(tap & CONT_A) key(CONIO_KEY_ENTER);
    }
    else if(tap & CONT_X) key(CONIO_KEY_TAB);
    return true;
}

static void hint(int x, int y, const char *key, const char *action) {
    int n = (int)strlen(key), width = 8*n+12;
    conio_box(canvas, (conio_rect_t){x,y,width,20}, 0xff32465c);
    conio_box(canvas, (conio_rect_t){x+1,y+1,width-2,18}, 0xff18283a);
    conio_text(canvas, x+6, y+2, 0xffdae8f5, key, n);
    conio_text(canvas, x+width+6, y+2, 0xffa9bfd4, action, 10);
}

static void draw_signal(void) {
    uint32_t ink = colors[color];
    signal_controls[SWATCH].color = settings.accent = signal_window.accent = ink;
    snprintf(rate, sizeof(rate), "%2d / 12", motion[SPEED].value);
    const int bars[] = {6, 14, 20, 10, 4};
    for(int i = 0; i < 5; ++i)
        conio_box(canvas, (conio_rect_t){24+i*5,26-bars[i]/2,3,bars[i]}, ink);
    conio_text(canvas, 60, 18, 0xffeff6ff, "SIGNAL LAB", 10);
    conio_text(canvas, 396, 18, 0xffa6bdd2, label.text, 17);
    conio_box(canvas, (conio_rect_t){556,22,8,8}, ink);
    conio_text(canvas, 576, 18, ink, motion[FREEZE].value ? "HOLD" : "LIVE", 4);
    conio_box(canvas, (conio_rect_t){24,48,592,158}, 0xff344b63);
    conio_gradient(canvas, (conio_rect_t){25,49,590,156}, 0xff091626, 0xff112438);
    if(motion[GRID].value) {
        for(int x = 40; x <= 600; x += 40)
            conio_box(canvas, (conio_rect_t){x,56,1,142}, 0xff203446);
        for(int y = 67; y <= 187; y += 20)
            conio_box(canvas, (conio_rect_t){32,y,576,1}, 0xff203446);
    }
    int last = 0;
    for(int i = 0; i < 280; ++i) {
        float a = phase+i*.069f, v = shz_sinf(a);
        switch(signal_controls[SHAPE].value) {
            case 1: v = v > 0 ? .8f : -.8f; break;
            case 2: v = shz_asinf(v)*.63662f; break;
            case 3: v = .65f*v+.35f*shz_sinf(3*a+phase); break;
        }
        int y = 126+(int)(56*v);
        if(!i) last = y;
        conio_box(canvas, (conio_rect_t){40+i*2, y < last ? y : last, 2, abs(y-last)+3}, ink);
        last = y;
    }
    hint(24,422,"Stick","Move");
    hint(159,422,"A","Select");
    hint(280,422,"Y","Console");
    hint(408,422,"X","Next");
    hint(516,422,"Start","Exit");
    hint(24,448,"F1","Inspector");
    hint(159,448,"~","KOSH");
    hint(280,448,"F6","Window");
    hint(408,448,"Esc","Back");
    hint(516,448,"F12","Exit");
}

static int frame(pvr_render_ticket_t *ticket) {
    if(pvr_wait_ready()) return -1;
    pvr_scene_begin();
    if(pvr_list_begin(PVR_LIST_TR_POLY))
        return -1;
    int rc = conio_canvas_begin(canvas, 100);
    if(!rc) {
        draw_signal();
        kui_kosh_draw(&ui, shell, canvas);
    }
    int error = rc || conio_canvas_status(canvas);
    if(pvr_list_finish() || pvr_scene_finish_tracked(ticket)) return -1;
    if(!rc && conio_canvas_bind(canvas, ticket)) return -1;
    return error ? -1 : 0;
}

/* A generated RGB565 mip chain. Keep the 4, 2 and 1 pixel levels in
   main memory too, for inspecting levels smaller than a PVR texture. */
static uint32_t tiny[3][16];

static int tiny_preview(const kui_asset_t *asset, unsigned level, unsigned bank,
                        uint32_t *pixels) {
    if(asset != &assets[0] || bank || level < 4 || level > 6) return -1;
    memcpy(pixels,tiny[level-4],sizeof(tiny[0]));
    return 0;
}

static unsigned twiddle(unsigned x, unsigned y) {
    unsigned index = 0;
    for(unsigned i=0; i<6; ++i)
        index |= (((x>>i)&1)*2+((y>>i)&1))<<(2*i);
    return index;
}

static int prepare_preview(void) {
    static uint16_t pixels[5504] __attribute__((aligned(32)));
    static uint8_t ramp[64*64] __attribute__((aligned(32)));
    if(pvr_txr_surface_alloc(&surface,64,64,PVR_TXR_SURFACE_RGB565,
                             PVR_TXR_SURFACE_TWIDDLED,true) ||
       surface.byte_size > sizeof(pixels)) return -1;
    for(unsigned i=0; i<surface.mip_levels; ++i) {
        pvr_txr_level_info_t level;
        if(pvr_txr_surface_get_level(&surface,i,&level)) return -1;
        for(unsigned y=0; y<level.height; ++y) {
            for(unsigned x=0; x<level.width; ++x) {
                unsigned r = ((x^y)&1 ? 6 : 1)+4*i;
                unsigned g = x*64/level.width, b = y*32/level.height;
                pixels[level.offset/2+twiddle(x,y)] = (r<<11)|(g<<5)|b;
                if(i >= 4) tiny[i-4][y*level.width+x] = 0xff000000|(r<<19)|(g<<10)|(b<<3);
                if(!i) ramp[twiddle(x,y)] = y/4*16+x/4;
            }
        }
    }
    for(unsigned i=0; i<1024; ++i) {
        unsigned v = i&255;
        banks[i] = 0xff000000 | (i<256 ? v*0x10101 : v<<((i/256-1)*8));
    }
    pvr_set_pal_format(PVR_PAL_ARGB8888);
    if(pvr_set_pal_entries(0,banks,1024) ||
       pvr_txr_surface_upload(&surface,pixels,surface.byte_size,PVR_TXR_TRANSFER_CPU) ||
       conio_image_init(&image,&surface,0) ||
       pvr_txr_surface_alloc(&indexed,64,64,PVR_TXR_SURFACE_PAL8BPP,PVR_TXR_SURFACE_TWIDDLED,false) ||
       pvr_txr_surface_upload(&indexed,ramp,sizeof(ramp),PVR_TXR_TRANSFER_SQ) ||
       conio_image_init(&indices,&indexed,0) ||
       kui_inspector_init(&inspector,assets,2)) return -1;
    inspector.palette = banks;
    inspector.tiny_mip = tiny_preview;
    motion[TOOLS].image = &image;
    return 0;
}

int main(void) {
    pvr_init_params_t params = {
        .opb_sizes={PVR_BINSIZE_16,0,PVR_BINSIZE_32,0,0},
        .vertex_buf_size=1024*1024, .autosort_disabled=1, .opb_overflow_count=1
    };
    if(pvr_init(&params)) return 1;
    pvr_set_bg_color(.035f, .071f, .122f);
    bool bound = false;
    int result = 1;
    pvr_render_ticket_t last = {0};
    canvas = conio_canvas_create(640, 480);
    shell = kosh_console_create(74, 8);
    if(!canvas || !shell || prepare_preview() || kui_init(&ui, 640, 480) ||
       kui_show(&ui, &signal_window) || kui_show(&ui, &settings)) goto done;
    static const char *const commands[][2] = {
        {"inspect","inspect [system|timing|textures|maple|threads|markers|heap]"},
        {"trace","trace on|show|off   Timeline and capture"},
        {"workers","workers on|off   Start or stop two sample services"},
        {"speed", "speed 1..12"}, {"name", "name \"Channel 02\""},
        {"reset", "Reset signal"}, {"freeze", "Toggle hold"}, {"status", "Inspect signal"}
    };
    for(unsigned i = 0; i < sizeof(commands)/sizeof(*commands); ++i)
        if(kosh_command_register(kosh_console_context(shell), commands[i][0],
                                 commands[i][1], command, NULL)) goto done;
    if(kosh_debug_attach(&debug,shell)) goto done;
    if(conio_output_bind(kosh_console_output, shell)) goto done;
    bound = true;
    conio_printf("Try speed 8, freeze or help. Pad X toggles hold.\n");
    kosh_console_run(shell, "status");
    uint64_t then = timer_ms_gettime64();
    while(poll_input()) {
        uint64_t now = timer_ms_gettime64();
        unsigned ms = now-then > 250 ? 250 : (unsigned)(now-then);
        then = now;
        kosh_console_update(shell, ms);
        if(kosh_serial_attached(shell) && kosh_serial_poll(shell) < 0 &&
           (errno == EIO || errno == ENODEV || errno == EBUSY)) {
            kosh_serial_attach(shell,NULL,false);
            kosh_console_printf(shell,"Serial port unavailable\n");
        }
        if(capture) kos_trace_mark(motion[SPEED].value);
        if(!motion[FREEZE].value) {
            phase += motion[SPEED].value*.001f*ms;
            if(phase > 6.2831853f) phase -= 6.2831853f;
        }
        if(kui_find(&ui, inspector.window.title)) {
            kui_inspector_mark(&inspector, "Update interval", ms*1000, colors[color]);
            kui_inspector_update(&inspector);
        }
        if(frame(&last)) { perror("desktop frame"); goto done; }
    }
    result = 0;
done:
    kosh_debug_detach(&debug);
    if(stop_trace()) return 1;
    if(stop_workers()) return 1;
    if(bound && conio_output_unbind(kosh_console_output, shell)) return 1;
    if(shell && kosh_console_destroy(shell)) return 1;
    if(last.id && pvr_render_ticket_wait(&last, PVR_RENDER_STAGE_COMPLETE, 2000)) return 1;
    if(canvas && conio_canvas_destroy(canvas)) return 1;
    if(indexed.vram) pvr_txr_surface_release(&indexed);
    if(surface.vram) pvr_txr_surface_release(&surface);
    if(pvr_shutdown()) return 1;
    return result;
}

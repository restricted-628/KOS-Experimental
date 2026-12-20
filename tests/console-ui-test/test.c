/* Exercise public input and command paths with a recording drawing sink. */
#include <dc/kui_kosh.h>
#include <dc/kui_dialog.h>
#include <assert.h>
#include <dc/scif.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

struct conio_canvas {
    int top, boxes, gradients;
    unsigned icons, images;
    conio_rect_t clip;
    char text[4096];
};

conio_rect_t conio_canvas_bounds(const conio_canvas_t *c) {
    (void)c;
    return (conio_rect_t){0,0,640,480};
}

void conio_box(conio_canvas_t *c, conio_rect_t r, uint32_t argb) {
    (void)argb;
    if(!c->boxes++) c->top = r.y;
}

void conio_gradient(conio_canvas_t *c, conio_rect_t r, uint32_t top, uint32_t bottom) {
    (void)bottom;
    ++c->gradients;
    conio_box(c,r,top);
}

void conio_icon(conio_canvas_t *c, int x, int y, uint32_t color, conio_icon_t icon) {
    (void)x; (void)y; (void)color;
    assert((unsigned)icon <= CONIO_ICON_PROMPT);
    c->icons |= 1u << icon;
}

conio_rect_t conio_get_clip(const conio_canvas_t *c) {
    return c->clip.w ? c->clip : conio_canvas_bounds(c);
}

conio_rect_t conio_clip(conio_canvas_t *c, conio_rect_t r) {
    conio_rect_t old = conio_get_clip(c);
    c->clip = r;
    return old;
}

void conio_image_draw(conio_canvas_t *c, conio_rect_t r, const conio_image_t *image,
                      bool preserve_aspect) {
    (void)preserve_aspect;
    ++c->images; (void)r; (void)image;
}

void conio_text(conio_canvas_t *c, int x, int y, uint32_t argb,
                const char *text, int columns) {
    (void)x; (void)y; (void)argb;
    if(columns <= 0) return;
    assert(strlen(c->text)+strlen(text)+2 <= sizeof(c->text));
    strncat(c->text, text, columns);
    strcat(c->text, "\n");
}

void conio_text_size(conio_canvas_t *c, int x, int y, uint32_t argb,
                     const char *text, int columns, int width, int height) {
    assert(width > 0 && height == 2*width);
    conio_text(c,x,y,argb,text,columns);
}

static int calls;
static int once(kosh_context_t *ctx, int argc, const char *const argv[], void *data) {
    assert(argc == 3 && !strcmp(argv[1], "two words") && !*argv[2] && !argv[3]);
    assert(kosh_console_destroy(data) == -1 && errno == EBUSY);
    assert(kosh_command_unregister(ctx, argv[0]) == 0);
    return ++calls;
}

static void type(kosh_console_t *c, const char *s) {
    while(*s) assert(kosh_console_key(c, *s++));
}

static void console_test(void) {
    conio_canvas_t frame = {0};
    kosh_console_t *c = kosh_console_create(74, 8);
    assert(c && !kosh_console_key(c, 'x'));
    kosh_context_t *ctx = kosh_console_context(c);
    assert(kosh_command_register(ctx, "once", "Run once", once, c) == 0);
    assert(kosh_command_register(ctx, "once", "Duplicate", once, c) < 0 && errno == EEXIST);
    assert(kosh_console_key(c, '~'));
    kosh_console_update(c, 90);
    kosh_console_draw(c, &frame);
    assert(frame.top == -94 && frame.gradients && (frame.icons & (1u << CONIO_ICON_PROMPT)));
    kosh_console_show(c, false);
    kosh_console_update(c, 90);
    frame = (conio_canvas_t){0};
    kosh_console_draw(c, &frame);
    assert(!frame.boxes);
    kosh_console_show(c, true);
    kosh_console_update(c, 500);
    type(c, "on\t'two words' \"\"\r");
    assert(calls == 1 && kosh_execute_line(ctx, "once") < 0 && errno == ENOENT);
    type(c, "echo last\rdraft");
    kosh_console_key(c, CONIO_KEY_UP);
    kosh_console_key(c, CONIO_KEY_DOWN);
    kosh_console_draw(c, &frame);
    assert(frame.top == 0 && strstr(frame.text, "draft\n"));
    for(int i = 0; i < 120; ++i) kosh_console_printf(c, "line %03d\n", i);
    kosh_console_key(c, CONIO_KEY_PAGE_UP);
    frame = (conio_canvas_t){0};
    kosh_console_draw(c, &frame);
    assert(strstr(frame.text, "line 111\n") && !strstr(frame.text, "line 119\n"));
    assert(kosh_console_run(c, "clear") == 0);
    assert(kosh_console_run(c, "close") == 0 && !kosh_console_open(c));
    assert(kosh_console_destroy(c) == 0);
}

static void windows_test(void) {
    kui_context_t ui;
    conio_edit_t edit = {0};
    const char *options[] = {"alpha", "beta", "gamma"};
    kui_control_t items[] = {
        {KUI_CHECK, {4,4,100,18}, .text="flag"},
        {KUI_SLIDER, {4,26,100,18}, .min=-10, .max=10},
        {KUI_BUTTON, {4,48,100,18}, .disabled=true},
        {KUI_EDIT, {4,70,100,20}, .edit=&edit},
        {KUI_LIST, {4,94,100,40}, .items=options, .count=3}
    };
    kui_window_t one = {.title="first", .rect={10,10,130,176}, .controls=items, .count=5};
    kui_window_t two = {.title="second", .rect={120,10,130,120}, .closable=true};
    assert(!kui_init(&ui,320,240) && !kui_show(&ui,&one) && !kui_show(&ui,&two));
    assert(kui_window_at(&ui,125,24) == &two);
    kui_key(&ui, CONIO_KEY_F6);
    assert(kui_front(&ui) == &one);
    kui_pointer(&ui,112,131,true,0);
    kui_pointer(&ui,112,185,false,0);
    assert(items[4].first == 1 && items[4].value == 0);
    kui_key(&ui, CONIO_KEY_F6);
    assert(kui_front(&ui) == &two);
    kui_pointer(&ui,20,46,true,0);
    assert(kui_front(&ui) == &one);
    assert(kui_pointer(&ui,20,46,false,0).action == KUI_CHANGE && items->value);
    kui_pointer(&ui,20,68,true,0);
    kui_pointer(&ui,319,200,true,0);
    assert(items[1].value == 10);
    kui_cancel(&ui);
    kui_pointer(&ui,0,0,false,0);
    assert(items[1].value == 10);
    kui_key(&ui,CONIO_KEY_TAB);
    assert(one.focus == &items[3]);
    kui_key(&ui,'a'); kui_key(&ui,'b'); kui_key(&ui,CONIO_KEY_LEFT); kui_key(&ui,'c');
    assert(!strcmp(edit.text, "acb"));
    kui_key(&ui,CONIO_KEY_TAB);
    assert(kui_key(&ui,CONIO_KEY_END).action == KUI_CHANGE);
    assert(items[4].first == 1 && items[4].value == 2);
    kui_dismiss(&ui,&two);
    two.modal = true;
    assert(!kui_show(&ui,&two) && !kui_window_at(&ui,20,46));
    assert(kui_show(&ui,&one) == -1 && errno == EBUSY);
    assert(kui_key(&ui,CONIO_KEY_ESCAPE).action == KUI_CLOSED);
    kui_pointer(&ui,20,20,true,0);
    kui_pointer(&ui,319,239,false,0);
    assert(one.rect.x == 190 && one.rect.y == 64);
    conio_canvas_t frame = {0};
    kui_draw(&ui,&frame);
    assert(frame.gradients && (frame.icons & (1u << CONIO_ICON_CHECK)));
    assert(strstr(frame.text,"gamma") && strstr(frame.text,"acb"));
    kui_dismiss(&ui,&one);
    assert(!kui_front(&ui));
}

/* KOSH gets exclusive input while open. The GUI keeps its focused field
   but must not resume a drag or click on release after the handoff. */
static void combined_test(void) {
    kui_context_t ui;
    conio_edit_t field = {0};
    kui_control_t controls[] = {
        {KUI_EDIT, {4,4,100,20}, .edit=&field},
        {KUI_CHECK, {4,30,100,20}, .text="Check"}
    };
    kui_window_t panel = {.title="Tools", .rect={0,0,120,90}, .closable=true,
                          .controls=controls, .count=2};
    kosh_console_t *shell = kosh_console_create(36, 4);
    assert(shell && !kui_init(&ui,320,240) && !kui_show(&ui,&panel));
    assert(kui_kosh_key(&ui,shell,'a').action == KUI_CHANGE);
    kui_kosh_pointer(&ui,shell,10,10,true,0);
    assert(ui.dragging);
    kui_kosh_key(&ui,shell,'~');
    assert(kosh_console_open(shell) && !ui.capture);
    for(const char *s = "echo hello\r"; *s; ++s)
        assert(kui_kosh_key(&ui,shell,*s).action == KUI_NONE);
    assert(!strcmp(field.text,"a"));
    conio_canvas_t frame = {0};
    kosh_console_update(shell,180);
    kui_kosh_draw(&ui,shell,&frame);
    char *title = strstr(frame.text,"Tools");
    char *prompt = strstr(frame.text,"KOSH");
    assert(title && prompt && title < prompt && strstr(prompt,"hello"));
    kui_kosh_pointer(&ui,shell,90,60,false,0);
    kui_kosh_pointer(&ui,shell,90,60,true,0);
    kui_kosh_key(&ui,shell,CONIO_KEY_ESCAPE);
    assert(!kosh_console_open(shell) && kui_front(&ui)==&panel);
    kui_kosh_pointer(&ui,shell,90,60,true,0);
    kui_kosh_pointer(&ui,shell,90,60,false,0);
    assert(!controls[1].value && panel.rect.x == 0 && panel.rect.y == 0);
    kui_kosh_key(&ui,shell,'b');
    assert(!strcmp(field.text,"ab"));
    kui_kosh_pointer(&ui,shell,90,60,true,0);
    assert(kui_kosh_pointer(&ui,shell,90,60,false,0).action == KUI_CHANGE);
    assert(controls[1].value);
    kui_dismiss(&ui,&panel);
    assert(!kosh_console_destroy(shell));
}

static kui_event_t click(kui_context_t *ui, int x, int y) {
    kui_pointer(ui, x, y, true, 0);
    return kui_pointer(ui, x, y, false, 0);
}

static void controls_test(void) {
    kui_context_t ui;
    kui_plot_t plot = {0};
    kui_control_t controls[] = {
        {KUI_SCROLL, {4,4,16,100}, .min=-10, .max=90, .step=3, .page=15},
        {KUI_SCROLL, {28,4,120,18}, .max=50},
        {KUI_PLOT, {28,36,120,56}, .plot=&plot}
    };
    kui_window_t w = {.title="Graph", .rect={10,10,200,150}, .controls=controls,
                      .count=3, .resizable=true, .closable=true};
    assert(!kui_init(&ui,640,480) && !kui_show(&ui,&w));
    assert(kui_find(&ui,"Graph") == &w && !kui_find(&ui,"other"));
    assert(kui_key(&ui,CONIO_KEY_DOWN).action == KUI_CHANGE && controls[0].value == 3);
    kui_key(&ui,CONIO_KEY_BACK_TAB);
    assert(w.focus == &controls[1]);
    kui_pointer(&ui,40,46,true,0);
    kui_pointer(&ui,180,46,false,0);
    assert(controls[1].value == 50);
    kui_pointer(&ui,16,128,true,0);
    kui_pointer(&ui,16,128,false,0);
    assert(controls[0].value == 18);
    kui_pointer(&ui,16,128,false,1);
    assert(controls[0].value == 15);
    assert(click(&ui,145,20).action == KUI_RESIZED && w.state == KUI_MINIMIZED);
    conio_canvas_t minimized = {0};
    kui_draw(&ui,&minimized);
    assert(minimized.icons & (1u << CONIO_ICON_RESTORE));
    assert(!(minimized.icons & (1u << CONIO_ICON_GRIP)));
    assert(!kui_window_at(&ui,18,42) && !kui_client(&w).h);
    kui_key(&ui,CONIO_KEY_ENTER);
    assert(w.state == KUI_NORMAL);
    assert(click(&ui,172,20).action == KUI_RESIZED && w.rect.w == 640);
    assert(click(&ui,603,10).action == KUI_RESIZED && w.rect.w == 200);
    kui_pointer(&ui,206,155,true,0);
    kui_pointer(&ui,235,174,false,0);
    assert(w.rect.w == 229 && w.rect.h == 169);
    for(int i = 0; i < 120; ++i) kui_plot_push(&plot, i, 0);
    assert(plot.used == KUI_SAMPLES && plot.samples[plot.next] == 24);
    conio_canvas_t frame = {0};
    kui_draw(&ui,&frame);
    assert(frame.boxes > KUI_SAMPLES);
    unsigned chrome = (1u << CONIO_ICON_MINIMIZE) | (1u << CONIO_ICON_MAXIMIZE) |
                      (1u << CONIO_ICON_CLOSE) | (1u << CONIO_ICON_GRIP);
    assert((frame.icons & chrome) == chrome);
    kui_dismiss(&ui,&w);
    assert(kui_window_state(&ui,&w,KUI_NORMAL) == -1 && errno == ENOENT);
}

static void forms_test(void) {
    kui_context_t ui;
    kui_dialog_t d;
    assert(!kui_init(&ui,640,480));
    assert(!kui_color_picker(&ui,&d,"Ink",0xff804020));
    assert(kui_confirm(&ui,&d,"Reuse","Busy",NULL,NULL) == -1 && errno == EBUSY);
    assert(kui_dialog_event(&ui,&d,kui_key(&ui,CONIO_KEY_LEFT)) == KUI_PENDING);
    assert(kui_dialog_color(&d) == 0xfe804020 && d.controls[8].color == 0xfe804020);
    assert(kui_dialog_event(&ui,&d,kui_key(&ui,27)) == KUI_CANCELLED && !ui.count);
    kui_property_t value = {"Step",10,-20,20,5};
    assert(!kui_properties(&ui,&d,"Speed",&value,1));
    kui_key(&ui,CONIO_KEY_RIGHT);
    kui_key(&ui,CONIO_KEY_TAB);
    assert(kui_dialog_event(&ui,&d,kui_key(&ui,13)) == KUI_ACCEPTED);
    assert(kui_dialog_value(&d,0) == 15 && value.value == 10 && !ui.count);
    assert(!kui_confirm(&ui,&d,"Reset","OK?",NULL,NULL));
    kui_key(&ui,CONIO_KEY_TAB);
    assert(kui_dialog_event(&ui,&d,kui_key(&ui,13)) == KUI_CANCELLED);
    kui_log_t log;
    assert(!kui_log_init(&log,(conio_rect_t){0,0,96,60}));
    for(int i=0; i<80; ++i) kui_log_printf(&log,"line %d\n",i);
    assert(log.view.count == 64 && log.view.first == 61);
    assert(!strcmp(log.view.items[0],"line 17") && !strcmp(log.view.items[62],"line 79"));
    log.view.first = 4;
    kui_log_write(&log,"new\n",4);
    assert(log.view.first == 3 && !strcmp(log.view.items[3],"line 21"));
}

static void receiver_test(void) {
    kosh_console_t *c = kosh_console_create(74,8);
    kosh_receiver_t rx = {0};
    assert(c && !kosh_console_feed(c,&rx,"ec",2));
    assert(kosh_console_feed(c,&rx,"ho ok\r\nhistory\n",15) == 2);
    assert(!kosh_console_open(c));
    kosh_console_show(c,true);
    char too_long[258];
    memset(too_long,' ',sizeof(too_long));
    memcpy(too_long,"close",5);
    too_long[257]='\n';
    assert(kosh_console_feed(c,&rx,too_long,sizeof(too_long)) == -1 && errno == E2BIG);
    assert(kosh_console_feed(c,&rx,"close\0\n",7) == -1 && errno == EINVAL);
    assert(kosh_console_open(c));
    assert(kosh_console_feed(c,&rx,"closx\be\n",8) == 1 && !kosh_console_open(c));
    assert(!kosh_console_destroy(c));
}

static int room;
static uint32_t sequence;

int scif_get_status(scif_status_t *status) {
    status->event_sequence = sequence;
    return 0;
}

static const char *incoming;
static char sent[64];
static unsigned written;

int scif_try_write(int byte) {
    if(!room) { errno = EAGAIN; return -1; }
    --room;
    sent[written++] = byte;
    return 1;
}

int scif_read_buffer_nonblock(uint8_t *buf, size_t size) {
    assert(size == 1);
    if(!*incoming) return 0;
    *buf = *incoming++;
    return 1;
}

static int detach(kosh_context_t *ctx, int argc, const char *const argv[], void *data) {
    (void)ctx; (void)argc; (void)argv;
    kosh_serial_attach(data,NULL,false);
    return 0;
}

static void serial_test(void) {
    kosh_console_t *c = kosh_console_create(40,5);
    kosh_serial_t bridge;
    assert(c && kosh_serial_poll(c) < 0 && errno == ENOTCONN);
    assert(!kosh_command_register(kosh_console_context(c),"detach","",detach,c));
    kosh_serial_attach(c,&bridge,false);
    kosh_console_show(c,true);
    incoming = "close\n";
    kosh_console_printf(c,"ready\n");
    room = 3;
    assert(!kosh_serial_poll(c) && bridge.used == 3 && !strcmp(sent,"rea"));
    room = 3;
    assert(!kosh_serial_poll(c) && !bridge.used && !strcmp(sent,"ready\n"));
    assert(kosh_console_open(c) && *incoming == 'c');
    for(unsigned i=0; i<sizeof(bridge.tx)+7; ++i) kosh_console_output(c,"a",1);
    assert(bridge.dropped == 7);
    kosh_serial_attach(c,&bridge,true);
    incoming = "clo";
    assert(!kosh_serial_poll(c) && kosh_console_open(c));
    ++sequence;
    incoming = "se\n";
    assert(kosh_serial_poll(c) < 0 && errno == EIO && kosh_console_open(c) && !bridge.duplex);
    kosh_serial_attach(c,&bridge,true);
    incoming = "close\r\ndetach\nhelp\n";
    assert(kosh_serial_poll(c) == 2 && !kosh_console_open(c));
    assert(!kosh_serial_attached(c) && !strcmp(incoming,"help\n"));
    assert(!kosh_console_destroy(c));
}

static void painted(conio_canvas_t *c, conio_rect_t r, void *data) {
    conio_rect_t clip = conio_get_clip(c);
    assert(r.w == 120 && clip.w == 100 && clip.h == 20);
    ++*(int *)data;
}

static void panels_test(void) {
    kui_context_t ui;
    conio_canvas_t canvas = {0};
    int paints = 0;
    const conio_image_t *image = (const void *)&canvas;
    kui_control_t items[] = {
        {KUI_PANEL,{10,10,100,60},.content_width=120,.content_height=100,.flow=KUI_COLUMN},
        {KUI_CHECK,{0,0,98,20},.parent=1,.radio_group=1,.value=1},
        {KUI_CHECK,{0,0,98,20},.parent=1,.radio_group=1},
        {KUI_CUSTOM,{0,0,120,20},.parent=1,.paint=painted,.data=&paints},
        {KUI_PANEL,{0,0,100,20},.parent=1,.flow=KUI_ROW,.gap=4},
        {KUI_BUTTON,{0,0,40,20},.parent=5,.image=image},
        {KUI_BUTTON,{0,0,40,20},.parent=5},
        {KUI_BUTTON,{130,0,40,20},.anchors=KUI_ANCHOR_RIGHT}
    };
    kui_window_t w = {.title="Panel",.rect={0,0,180,138},.controls=items,.count=8,.resizable=true};
    assert(!kui_init(&ui,640,480) && !kui_show(&ui,&w));
    assert(click(&ui,12,60).action == KUI_CHANGE && !items[1].value && items[2].value);
    assert(!click(&ui,12,100).control);
    assert(kui_pointer(&ui,12,60,false,-1).control == items && items->scroll_y == 20);
    assert(click(&ui,57,82).control == &items[6]);
    items->scroll_y = 0;
    w.focus = &items[2];
    kui_key(&ui,CONIO_KEY_TAB);
    assert(w.focus == &items[5] && items->scroll_y == 20);
    items->disabled = true;
    assert(!click(&ui,57,82).control);
    items->disabled = false;
    assert(!kui_cursor(&ui,image,12,16,2,3) && kui_cursor(&ui,image,12,16,12,3) < 0);
    kui_draw(&ui,&canvas);
    assert(paints == 1 && canvas.images == 2 && conio_get_clip(&canvas).w == 640);
    assert(!kui_window_state(&ui,&w,KUI_MAXIMIZED));
    assert(click(&ui,600,32).control == &items[7]);
    kui_dismiss(&ui,&w);
    items[1].parent = 2;
    assert(kui_show(&ui,&w) < 0 && errno == EINVAL);
}

static void menu_test(void) {
    kui_context_t ui;
    const char *labels[] = {"Open"};
    kui_control_t leaf = {KUI_MENU,{2,2,80,20},.items=labels,.count=1};
    kui_window_t sub = {.title="Leaf",.controls=&leaf,.count=1,.rect={0,0,90,60},.modal=true};
    kui_window_t *branches[] = {&sub};
    kui_control_t root = leaf;
    root.submenus = branches;
    kui_window_t w = {.title="Menu",.controls=&root,.count=1,.rect={0,0,90,60},.modal=true};
    assert(!kui_init(&ui,320,240) && !kui_show(&ui,&w));
    kui_key(&ui,CONIO_KEY_RIGHT);
    assert(kui_front(&ui) == &sub && sub.menu_parent == &w);
    assert(kui_key(&ui,CONIO_KEY_LEFT).action == KUI_CLOSED && kui_front(&ui) == &w);
    click(&ui,10,30);
    assert(kui_key(&ui,CONIO_KEY_ENTER).control == &leaf);
    kui_dismiss(&ui,&w);
    assert(!ui.count && !sub.menu_parent);
}

int main(void) {
    menu_test();
    panels_test();
    serial_test();
    controls_test();
    forms_test();
    receiver_test();
    console_test();
    windows_test();
    combined_test();
    puts("KOSH dropdown, command context, Conio editor and KUI input passed");
}

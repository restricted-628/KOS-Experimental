/* KallistiOS: chronological system activity and user markers. */
#include <dc/kui_timeline.h>
#include <dc/asic.h>
#include <stdio.h>

enum { HOLD, SPAN, AGE, PLOT, SCALE, EVENT };

static void draw_trace(conio_canvas_t *c, conio_rect_t r, void *data) {
    static const char *const names[] = {"Thread","Fiber","VBlank","Maple","PVR","User"};
    static const uint32_t colors[] = {
        0xff83bcff,0xffc59cff,0xff64eed1,0xffffb65d,0xffff887a,0xfff2ef91
    };
    kui_timeline_t *v = data;
    kui_control_t *age = &v->controls[AGE];
    if(!v->controls[HOLD].value) {
        v->count = kos_trace_copy(v->trace,v->samples,KUI_TRACE_SAMPLES,&v->total);
        age->max = v->count > 1 ? (int)v->count-1 : 1;
        age->disabled = v->count < 2;
        if(age->disabled || age->value > age->max) age->value = 0;
    }

    char text[80];
    uint32_t ink = 0xffe5efff;
    snprintf(text,sizeof(text),"%s     %u buffered / %llu captured",
             kos_trace_automatic() ? "System + user" : "User only", v->count,
             (unsigned long long)v->total);
    conio_text(c,r.x,r.y,ink,text,r.w/8);
    int x = r.x+64, y = r.y+24, width = r.w-66, pitch = (r.h-58)/KTRACE_LANES;
    for(int i = 0; i < KTRACE_LANES; ++i) {
        conio_text(c,r.x,y+i*pitch,colors[i],names[i],7);
        conio_box(c,(conio_rect_t){x,y+i*pitch,width,pitch-3},0xff112134);
    }
    for(int tick=1; tick<5; ++tick)
        conio_box(c,(conio_rect_t){x+width*tick/5,y,1,pitch*KTRACE_LANES},0xff26384b);
    if(!v->count) return;
    uint64_t end = v->samples[v->count-1].usec;
    unsigned span = v->controls[SPAN].value * 1000;
    unsigned selected = v->count-1-age->value;
    if(end-v->samples[selected].usec > span) end = v->samples[selected].usec;
    for(unsigned i = 0; i < v->count; ++i) {
        const kos_trace_event_t *e = &v->samples[i];
        uint64_t delta = end-e->usec;
        if(delta > span) continue;
        int px = x+width-3-(int)((uint32_t)delta*(uint32_t)(width-3)/span);
        if(i == selected)
            conio_box(c,(conio_rect_t){px,y,1,pitch*KTRACE_LANES},0x90ffffff);
        conio_box(c,(conio_rect_t){px,y+e->kind*pitch,3,pitch-3},
                  i == selected ? ink : colors[e->kind]);
    }
    const kos_trace_event_t *e = &v->samples[selected];
    const char *name = names[e->kind];
    if(e->kind == KTRACE_PVR) {
        switch(e->value) {
            case ASIC_EVT_PVR_RENDERDONE_VIDEO: name = "Video done"; break;
            case ASIC_EVT_PVR_RENDERDONE_ISP: name = "ISP done"; break;
            case ASIC_EVT_PVR_RENDERDONE_TSP: name = "TSP done"; break;
            case ASIC_EVT_PVR_DMA: name = "PVR DMA"; break;
            case ASIC_EVT_PVR_YUV_DONE: name = "YUV done"; break;
            default: name = "List done"; break;
        }
    }
    else if(e->kind == KTRACE_VBLANK)
        name = e->value == ASIC_EVT_PVR_VBLANK_BEGIN ? "VBlank in" : "VBlank out";
    else if(e->kind == KTRACE_MAPLE)
        name = e->value == ASIC_EVT_MAPLE_DMA ? "Maple DMA" : "Maple error";
    snprintf(text,sizeof(text),"%s   T%d   0x%08lx   %llu us",name,
             e->tid,(unsigned long)e->value,(unsigned long long)e->usec);
    conio_text(c,r.x,r.y+r.h-21,ink,text,r.w/8);
}

void kui_timeline_init(kui_timeline_t *v, const kos_trace_t *t) {
    *v = (kui_timeline_t){.trace=t};
    v->window = (kui_window_t){.title="KUI   /   Timeline", .rect={64,68,512,324},
        .controls=v->controls, .count=6, .closable=true, .resizable=true};
    v->controls[HOLD] = (kui_control_t){KUI_CHECK,{14,12,76,24},.text="Hold"};
    v->controls[SCALE] = (kui_control_t){KUI_LABEL,{104,12,72,24},.text="Span ms"};
    v->controls[SPAN] = (kui_control_t){KUI_SPIN,{176,12,88,24},.value=50,.min=1,.max=999};
    v->controls[EVENT] = (kui_control_t){KUI_LABEL,{292,12,108,24},.text="Events back"};
    v->controls[AGE] = (kui_control_t){KUI_SPIN,{404,12,88,24},.max=1,.disabled=true};
    v->controls[PLOT] = (kui_control_t){KUI_CUSTOM,{14,50,484,236},
        .anchors=KUI_STRETCH_X|KUI_STRETCH_Y,.paint=draw_trace,.data=v};
}

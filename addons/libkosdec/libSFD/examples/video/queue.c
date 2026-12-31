/* Copyright (C) 2026 Joseph Black */
/* A disc movie, one audio lease and a separate PVR owner. The stress
   variant adds an inset, a held pause and a deliberate renderer stall. */
#include <kos.h>
#include <errno.h>
#include <kosdec/adx_auto.h>
#include <kosdec/sfd_queue.h>
#include <kosdec/sfd_disc_file.h>
#include <malloc.h>
#include <stdalign.h>
#include <string.h>
#ifndef SFD_OIX
#define SFD_OIX 0
#endif
_Static_assert(SFD_OIX == 0 || SFD_OIX == 1, "SFD_OIX must be 0 or 1");
#if SFD_OIX
#ifndef SFD_SINGLE_MOVIE
#error "The OIX decoder workspace requires a single movie"
#endif
#include "oix_workspace.h"
static struct mapped_workspace decoder;
#else
#if defined(SFD_OIX_PAGE_KIB) && SFD_OIX_PAGE_KIB != 4
#error "Large AMX3 decoder pages require SFD_OIX=1"
#endif
KOS_INIT_FLAGS(INIT_DEFAULT);
#endif

#define CHECK(x) do { if(!(x)) { printf("QUEUE FAIL line %d errno=%d\n", __LINE__, errno); \
    for(;;) thd_sleep(500); } } while(0)

#ifdef SFD_SINGLE_MOVIE
enum { STRESS = 0, MOVIE_COUNT = 1 };
#else
enum { STRESS = 1, MOVIE_COUNT = 2 };
#endif

#define MAIN_MOVIE "/cd/wide.sfd"
#ifdef SFD_ONE_TRACK
#define ALTERNATE_TRACK 0
#else
#define ALTERNATE_TRACK 0xc1
#endif

#ifndef SFD_VBLANK_LEAD
#define SFD_VBLANK_LEAD 0
#endif

/* Decoded frames on the media side, separate from the three upload slots. */
#ifndef SFD_PICTURE_SLOTS
#define SFD_PICTURE_SLOTS 5
#endif
#ifndef SFD_PROFILE_SECONDS
#define SFD_PROFILE_SECONDS 0
#endif
_Static_assert(SFD_PICTURE_SLOTS > 0, "A movie needs at least one picture slot");

#if defined(SFD_640X448)
enum { MAIN_WIDTH = 640, MAIN_HEIGHT = 448, TEX_HEIGHT = 512, STEP = 3000,
       PROFILE = KOSDEC_SFD_PICTURE_640X448 };
#elif defined(SFD_640X480)
enum { MAIN_WIDTH = 640, MAIN_HEIGHT = 480, TEX_HEIGHT = 512, STEP = 3000,
       PROFILE = KOSDEC_SFD_PICTURE_640X480 };
#elif defined(SFD_480X336)
enum { MAIN_WIDTH = 480, MAIN_HEIGHT = 336, TEX_HEIGHT = 512, STEP = 3000,
       PROFILE = KOSDEC_SFD_PICTURE_480X336 };
#elif defined(SFD_QVGA)
enum { MAIN_WIDTH = 320, MAIN_HEIGHT = 240, TEX_HEIGHT = 256, STEP = 3000,
       PROFILE = KOSDEC_SFD_PICTURE_320X240 };
#else
enum { MAIN_WIDTH = 480, MAIN_HEIGHT = 336, TEX_HEIGHT = 512, STEP = 3003,
       PROFILE = KOSDEC_SFD_PICTURE_480X336 };
#endif

/* The 30 Hz 480×336 profile preserves the aspect of a 640×448 source. */
enum { SCALED_448 = MAIN_HEIGHT == 336 && STEP == 3000 };

struct movie {
    struct kosdec_sfd_playback_parts parts;
    struct kosdec_sfd_queue *queue;
    struct kosdec_sfd_title_storage area;
    void *source;
    pvr_txr_surface_t surface;
    size_t packed;
    pvr_poly_hdr_t header;
    unsigned width, height, tex_width, tex_height, pitch, uploads;
    bool paced;
};

static struct movie movies[2];
static struct kosdec_sfd_system system_state;
static alignas(32) unsigned char staging[32768];
static unsigned phase;
static uint64_t held_at, held_until;
static bool controlled;
static uint32_t last_position;
static uint32_t position(void) {
    /* A due picture can reach the renderer before visit() returns. */
    uint32_t sample = kosdec_sfd_queue_audio_position(movies[0].queue);
    irq_disable_scoped();
    return sample > last_position ? sample : last_position;
}
static uint32_t last_lag, peak_lag, first_starve;

static void prepare(struct movie *m, bool inset) {
    vid_mode_t mode;
    CHECK(!vid_get_mode(&mode));
    const struct kosdec_sfd_playback_config config = {
        .title = {.video_coded_bytes = 98304, .picture_slots = inset ? 5 : SFD_PICTURE_SLOTS,
            .expose_audio = true, .external_decoder = SFD_OIX,
#if SFD_OIX
            .split_decoder = workspace_split(),
#endif
            .input_queue_bytes = inset ? 0 : 65536,
            .profile = inset ? KOSDEC_SFD_PICTURE_160X128 : PROFILE},
        .audio_coded_bytes = inset ? 2048 : 65536,
        .pcm_frames = inset ? 1024 : 65536, .ring_frames = inset ? 1024 : 20480,
        .cadence = mode.cable_type == CT_VGA ? KOSDEC_SFD_VSYNC_VGA :
            (mode.flags & VID_PAL) ? KOSDEC_SFD_VSYNC_PAL : KOSDEC_SFD_VSYNC_NTSC,
        .alternate_audio_id = inset ? 0 : ALTERNATE_TRACK
    };
    struct kosdec_sfd_workspace_requirements work;
    CHECK(kosdec_sfd_playback_measure(&config, &work));
#if SFD_OIX
    /* AMX4 keeps YUV pictures in P1. The packed queue always stays in P1
       and is the sole source of PVR upload requests. */
    CHECK(!workspace_acquire(&decoder, work.decoder_bytes, work.decoder_alignment));
    m->area.decoder_memory = decoder.view;
    m->area.decoder_bytes = decoder.bytes;
#endif
    m->area.memory = memalign(work.alignment, work.bytes);
    m->area.bytes = work.bytes;
    CHECK(kosdec_sfd_playback_workspace_init(&m->area, &config, NULL, &m->parts));
    size_t bytes = kosdec_sfd_queue_bytes(config.title.profile);
    if(!inset)
        printf("QUEUE picture slots=%zu playback bytes=%zu queue bytes=%zu\n",
               config.title.picture_slots, work.bytes, bytes);
    m->queue = kosdec_sfd_queue_init(memalign(32, bytes), bytes, config.title.profile,
                                     &system_state, &m->parts);
    if(!inset)
        CHECK(!kosdec_sfd_queue_pack_yuv420(m->queue));
    /* At 32 kHz the 448-line presentation can prepare up to 150 ms
       ahead through the existing three slots. Other profiles keep 50 ms.
       The audio deadline still gates the actual display at VBlank. */
    m->paced = !inset && !STRESS && STEP == 3000 && !SFD_VBLANK_LEAD &&
        config.cadence != KOSDEC_SFD_VSYNC_PAL;
    if(m->paced)
        CHECK(!kosdec_sfd_queue_prerender(m->queue, 3, MAIN_HEIGHT == 448 || SCALED_448 ? 4800 : 1600));
    else
        CHECK(!kosdec_sfd_queue_configure(m->queue, 3, inset ? 0 : SFD_VBLANK_LEAD));
    if(inset) {
        ssize_t len = fs_load("/cd/small.sfd", &m->source);
        CHECK(len > 0 && kosdec_sfd_playback_set_audio_enabled(m->parts.playback, false));
        CHECK(kosdec_sfd_player_start_memory(m->parts.title.player, m->source, len) == KOSDEC_SFD_PLAYER_OK);
    } else {
        bytes = kosdec_sfd_disc_file_workspace_size();
        m->source = malloc(bytes);
        struct kosdec_sfd_disc_file *file = kosdec_sfd_disc_file_init(m->source, bytes,
            staging, sizeof(staging), 3000);
        CHECK(file && !kosdec_sfd_audio_stream_enable_gain(m->parts.stream));
        CHECK(!kosdec_sfd_audio_stream_enable_pan(m->parts.stream));
        CHECK(kosdec_sfd_player_start_disc_file(m->parts.title.player, file, MAIN_MOVIE) ==
              KOSDEC_SFD_PLAYER_OK);
    }
    /* Reserve a picture and a display field for 30 fps recovery. A longer
       forecast can discard a whole GOP on a brief input stall. */
    uint32_t lead = inset ? 0 : STEP == 3000 ? 4500 : 12000;
    CHECK(kosdec_sfd_playback_set_adaptive_sync(m->parts.playback, true, lead));
    m->tex_width = inset ? 256 : (MAIN_WIDTH > 512 ? 1024 : 512);
    m->tex_height = inset ? 128 : TEX_HEIGHT;
    m->width = inset ? 160 : MAIN_WIDTH;
    m->height = inset ? 128 : MAIN_HEIGHT;
    /* The main movie owns the global X32 stride. Keep the inset linear.
       UVs still use the power-of-two dimensions encoded in the polygon. */
    m->pitch = inset ? m->tex_width : m->width;
    if(!inset)
        pvr_txr_set_stride(m->pitch);
    CHECK(!pvr_txr_surface_alloc(&m->surface, m->pitch, m->height,
        PVR_TXR_SURFACE_YUV422, inset ? PVR_TXR_SURFACE_LINEAR : PVR_TXR_SURFACE_STRIDE, false));
    m->packed = m->pitch * m->height * 3 / 2;
    pvr_poly_cxt_t c;
    pvr_poly_cxt_txr(&c, inset ? PVR_LIST_TR_POLY : PVR_LIST_OP_POLY,
        PVR_TXRFMT_YUV422 | PVR_TXRFMT_NONTWIDDLED | (inset ? 0 : PVR_TXRFMT_X32_STRIDE),
        m->tex_width, m->tex_height, m->surface.vram,
        SCALED_448 && !inset ? PVR_FILTER_BILINEAR : PVR_FILTER_NONE);
    c.gen.culling = PVR_CULLING_NONE;
    pvr_poly_compile(&m->header, &c);
}

/* Runs exclusively on the media owner. The inset has its own clock. */
#if SFD_PROFILE_SECONDS > 0
/* Optional authoring feedback. Attribute new skips to the last picture
   processed by this service visit. Print only after audio has retired. */
_Static_assert(STEP == 3000 && !STRESS, "Profile one 30 fps movie");
static unsigned skip_bins[SFD_PROFILE_SECONDS];
static size_t last_skips;
#endif

static int visit(void *context, bool field) {
    (void)context;
    struct kosdec_sfd_playback_parts *p = &movies[0].parts;
    if(kosdec_sfd_queue_visit(movies[0].queue, field)) {
        struct kosdec_sfd_player_info info;
        kosdec_sfd_player_get_info(p->title.player, &info);
        printf("movie service failed at %zu demux=%d picture=%d source=%d\n",
               info.video_frames, info.demux_error, info.picture_error, info.source_error);
        return -1;
    }
    /* Avoid leaving pending device observations across two picture pulls. */
    int error = kosdec_sfd_system_service_audio(&system_state, p->playback);
    if(error) {
        errno = error;
        return -1;
    }
    if(STRESS && kosdec_sfd_queue_visit(movies[1].queue, field))
        return -1;
    struct kosdec_sfd_audio_stream_status a;
    CHECK(kosdec_sfd_audio_stream_get_status(p->stream, &a));
    CHECK(a.source_frames >= last_position);
    {
        irq_disable_scoped();
        last_position = a.source_frames;
    }
#if SFD_PROFILE_SECONDS > 0
    size_t skipped = kosdec_sfd_player_skipped_pictures(p->title.player);
    if(skipped > last_skips) {
        size_t index = kosdec_sfd_player_decoded_pictures(p->title.player) + skipped - 1;
        if(index / 30 < SFD_PROFILE_SECONDS)
            skip_bins[index / 30] += skipped - last_skips;
        last_skips = skipped;
    }
#endif
    if(!first_starve && a.starved_frames)
        first_starve = last_position;
    if(ALTERNATE_TRACK && !phase && a.source_frames >= 16000) {
        CHECK(!kosdec_sfd_playback_select_audio(p->playback, 0xc1));
        CHECK(kosdec_sfd_playback_request_volume(p->playback, -60));
        CHECK(kosdec_sfd_playback_request_pan(p->playback, 0, -5));
        phase = 1;
    }
    if(phase == 1) {
        int volume, pan;
        controlled = kosdec_sfd_audio_stream_get_applied_volume(p->stream, &volume) &&
            volume == -60 && kosdec_sfd_audio_stream_get_applied_pan(p->stream, 0, &pan) && pan == -5;
        if(controlled && a.source_frames >= 32000) {
            held_at = a.source_frames;
            phase = STRESS ? 2 : 4;
        }
    }
    if(phase == 2) {
        int r = kosdec_sfd_playback_set_paused(p->playback, true, 100);
        CHECK(!r || r == EAGAIN);
        if(!r) {
            held_at = a.source_frames;
            held_until = timer_ms_gettime64() + 400;
            phase = 3;
        }
    } else if(phase == 3) {
        CHECK(a.source_frames == held_at);
        if(timer_ms_gettime64() >= held_until) {
            CHECK(!kosdec_sfd_playback_set_paused(p->playback, false, 100));
            phase = 4;
        }
    } else if(phase == 4 && a.source_frames > held_at + 16000) {
        CHECK(!kosdec_sfd_playback_select_audio(p->playback, 0xc0));
        phase = 5;
    }
    return 0;
}

static void draw(struct movie *m, bool inset) {
    const float main_height = SCALED_448 ? 448 : MAIN_WIDTH == 640 ? MAIN_HEIGHT : 480;
    /* Keep bilinear samples inside the exact allocation. */
    const float edge = SCALED_448 && !inset ? 0.5f : 0.0f;
    float x = inset ? 450 : 0, y = inset ? 24 : (480 - main_height) * 0.5f;
    float w = inset ? 160 : 640, h = inset ? 128 : main_height;
    pvr_vertex_t vertices[4] __attribute__((aligned(32))) = {0};
    for(unsigned i = 0; i < 4; ++i) {
        vertices[i].flags = i == 3 ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
        vertices[i].x = x + ((i & 1) ? w : 0);
        vertices[i].y = y + ((i & 2) ? h : 0);
        vertices[i].z = inset ? 2.0f : 1.0f;
        vertices[i].u = ((i & 1) ? m->width - edge : edge) / m->tex_width;
        vertices[i].v = ((i & 2) ? m->height - edge : edge) / m->tex_height;
        vertices[i].argb = inset ? 0xb0ffffffu : 0xffffffffu;
    }
    CHECK(!pvr_list_begin(inset ? PVR_LIST_TR_POLY : PVR_LIST_OP_POLY));
    CHECK(!pvr_prim(&m->header, sizeof(m->header)));
    CHECK(!pvr_prim(vertices, sizeof(vertices)));
    CHECK(!pvr_list_finish());
}

/* Keep the previous PTS until its scene reaches scanout. A completed
   render has already stopped sampling its textures, even before the flip. */
static pvr_render_ticket_t pending;
static uint32_t pending_pts, first_ms, worst_pts;
static unsigned displayed_scenes, late_scenes, early_scenes, ahead;
static uint64_t start;

/* Only one scene can be pending. Capture the published audio sample at
   the flip, even when the renderer sleeps until the following picture. */
struct flip_sample {
    pvr_render_id_t id;
    uint32_t frames, field, ms;
};
static volatile struct flip_sample flip;
static uint32_t previous_field, longest_hold;
static bool short_hold;
static unsigned one_field, two_fields, longer;
static uint64_t total_lag;

static void on_display(pvr_event_t event, uint32_t detail, void *context) {
    (void)event;
    (void)detail;
    (void)context;
    pvr_pipeline_status_t status;
    if(!pvr_get_pipeline_status(&status))
        flip = (struct flip_sample){status.displayed_render_id, position(),
                                    pvr_get_vbl_count(), timer_ms_gettime64()};
}

static void displayed(void) {
    if(!pending.id)
        return;
    CHECK(!pvr_render_ticket_wait(&pending, PVR_RENDER_STAGE_DISPLAYED, 2000));
    struct flip_sample sample;
    {
        irq_disable_scoped();
        sample = flip;
    }
    CHECK(sample.id == pending.id);
    if(displayed_scenes) {
        uint32_t fields = sample.field - previous_field;
        short_hold = fields == 1;
        if(fields == 1)
            ++one_field;
        else if(fields == 2)
            ++two_fields;
        else
            ++longer;
        if(fields > longest_hold)
            longest_hold = fields;
    }
    previous_field = sample.field;
    uint32_t now = (uint64_t)sample.frames * 90000 / 32000;
    if(now < pending_pts) {
        ++early_scenes;
        if(pending_pts - now > ahead)
            ahead = pending_pts - now;
    }
    last_lag = now > pending_pts ? now - pending_pts : 0;
    if(last_lag > peak_lag) {
        peak_lag = last_lag;
        worst_pts = pending_pts;
    }
    if(last_lag >= STEP)
        ++late_scenes;
    if(!displayed_scenes)
        first_ms = sample.ms - (uint32_t)start;
    total_lag += last_lag;
    ++displayed_scenes;
    pending = (pvr_render_ticket_t){0};
}

int main(void) {
#if SFD_OIX
    printf("QUEUE OIX admission=%d CCR=%08lx MMUCR=%08lx MCR=%08lx BCR1=%08lx\n", oix_admission,
           (unsigned long)*(volatile uint32_t *)0xff00001c,
           (unsigned long)*(volatile uint32_t *)0xff000010,
           (unsigned long)startup_mcr, (unsigned long)startup_bcr1);
    if(oix_admission != 1) {
        puts("QUEUE FAIL OIX requires a supported memory profile and exclusive startup");
        return 1;
    }
#endif
    CHECK(!vid_init_checked(DM_640x480, PM_RGB565) && !pvr_init_defaults());
    pvr_set_bg_color(0, 0, 0);
    CHECK(!snd_stream_init_ex(2, 40960));
    CHECK(!kosdec_sfd_system_init(&system_state));
    if(STRESS)
        prepare(&movies[1], true);
    prepare(&movies[0], false);
    int handler = pvr_event_handler_add(PVR_EVENT_DISPLAY, on_display, NULL);
    CHECK(handler >= 0);
    struct kosdec_adx_auto service = {0};
    CHECK(!kosdec_adx_auto_start(&service, visit, NULL, 2));
    start = timer_ms_gettime64();
    unsigned scenes = 0;
    uint32_t pts = 0;
    struct kosdec_sfd_display_gate next = {0}, active;
    for(;;) {
        bool changed = false, finished = true;
        CHECK(timer_ms_gettime64() < start + 360000);
        for(unsigned i = 0; i < MOVIE_COUNT; ++i) {
            struct movie *m = &movies[i];
            struct kosdec_sfd_queue_status state;
            CHECK(!kosdec_sfd_queue_status(m->queue, &state));
            if(state.error)
                printf("movie %u error %d after %lu pictures\n", i, state.error,
                       (unsigned long)state.published);
            CHECK(!state.error);
            finished &= state.finished && !state.ready;
            struct kosdec_sfd_picture pic;
            int result = kosdec_sfd_queue_acquire(m->queue, &pic);
            if(result == EAGAIN)
                continue;
            CHECK(!result);
            if(STRESS && !i && m->uploads == 4) {
                struct kosdec_sfd_picture second;
                CHECK(kosdec_sfd_queue_acquire(m->queue, &second) == EBUSY);
                thd_sleep(120);
            }
            if(!i) {
                CHECK(pic.frame.timing.has_pts);
                pts = pic.frame.timing.pts;
                /* Capture the deadline while the picture is still on loan. */
                if(m->paced)
                    CHECK(!kosdec_sfd_picture_gate(&pic, 0, &next));
            }
            const void *pixels;
            if(i) {
                /* The linear inset needs padding to a 256-pixel pitch. */
                static alignas(32) uint8_t inset[256 * 128 * 3 / 2];
                CHECK(!kosdec_sfd_picture_yuv420(&pic, inset, m->pitch, m->height, sizeof(inset)));
                pixels = inset;
                CHECK(!kosdec_sfd_queue_release(&pic));
            } else {
                size_t bytes;
                CHECK(!kosdec_sfd_picture_yuv420_view(&pic, &pixels, &bytes));
                CHECK(bytes == m->packed);
            }
            pvr_txr_request_t *request;
            pvr_txr_request_status_t done;
            /* Only VRAM reuse needs render completion. Let DMA run across
               the display wait with the main picture still on loan. */
            if(pending.id)
                CHECK(!pvr_render_ticket_wait(&pending, PVR_RENDER_STAGE_COMPLETE, 2000));
            CHECK(!pvr_txr_surface_yuv_upload_async(&m->surface, PVR_TXR_YUV420,
                pixels, m->packed, &request));
            displayed();
            CHECK(!pvr_txr_request_wait(request, 2000, &done));
            CHECK(done.completed_macroblocks == m->pitch * m->height / 256);
            CHECK(!pvr_txr_request_destroy(request));
            if(!i)
                CHECK(!kosdec_sfd_queue_release(&pic));
            ++m->uploads;
            changed = true;
        }
        if(finished)
            break;
        if(!changed || !movies[0].uploads) {
            /* The inset can publish independently of the main movie. */
            if(STRESS)
                thd_sleep(1);
            else
                CHECK(!kosdec_sfd_queue_wait(movies[0].queue, 2000));
            continue;
        }
        CHECK(!pvr_wait_ready());
        pvr_scene_begin();
        if(movies[0].paced) {
            /* The preceding ticket reached DISPLAYED during the upload. */
            active = next;
            /* Prefer two fields at 30 fps. Recover a field only when at
               least one field behind audio, or a whole picture behind
               after a short hold. The audio deadline remains absolute. */
            active.catch_up_frames = short_hold ? (32000 + 29) / 30 : (32000 + 59) / 60;
            CHECK(!pvr_scene_set_present_gate(kosdec_sfd_display_ready, &active));
        }
        draw(&movies[0], false);
        if(STRESS && movies[1].uploads)
            draw(&movies[1], true);
        CHECK(!pvr_scene_finish_tracked(&pending));
        pending_pts = pts;
        ++scenes;
    }
    displayed();
    CHECK(!pvr_event_handler_remove(handler));
    struct kosdec_adx_auto_status status;
    CHECK(!kosdec_adx_auto_stop(&service, &status));
    struct kosdec_sfd_audio_stream_status audio;
    CHECK(kosdec_sfd_audio_stream_get_status(movies[0].parts.stream, &audio));
    printf("QUEUE scenes=%u ms=%lu frames=%lu starved=%lu controls=%u phase=%u\n",
        scenes, (unsigned long)(timer_ms_gettime64() - start), (unsigned long)audio.source_frames,
        (unsigned long)audio.starved_frames, controlled, phase);
    printf("QUEUE first=%lu ms sampled lag last=%lu peak=%lu ms first starvation at %lu\n",
        (unsigned long)first_ms, (unsigned long)last_lag / 90, (unsigned long)peak_lag / 90, (unsigned long)first_starve);
    printf("QUEUE displayed=%u lag >= one frame=%u peak at PTS=%lu ms\n",
        displayed_scenes, late_scenes, (unsigned long)worst_pts / 90);
    printf("QUEUE early=%u lead=%u ms\n", early_scenes, ahead / 90);
    CHECK(displayed_scenes && displayed_scenes == scenes);
    printf("QUEUE flip mean-lag-us=%lu fields one=%u two=%u longer=%u max=%lu\n",
        (unsigned long)(total_lag * 100 / 9 / displayed_scenes),
        one_field, two_fields, longer, (unsigned long)longest_hold);
    CHECK(!status.failures && scenes && (!ALTERNATE_TRACK || (controlled && phase == 5)) && audio.codec_end);
    size_t pictures = kosdec_sfd_player_decoded_pictures(movies[0].parts.title.player) +
        kosdec_sfd_player_skipped_pictures(movies[0].parts.title.player);
    CHECK(pictures && (!ALTERNATE_TRACK || pictures % 30 == 0) && audio.source_frames ==
        (uint64_t)pictures * STEP * 32000 / 90000);
#if SFD_PROFILE_SECONDS > 0
    CHECK((pictures + 29) / 30 <= SFD_PROFILE_SECONDS);
    for(size_t i = 0; i * 30 < pictures; ++i)
        printf("SFD COST %zu %u\n", i, skip_bins[i]);
    printf("SFD PROFILE %zu %zu\n", pictures, last_skips);
#endif
    for(unsigned i = 0; i < MOVIE_COUNT; ++i) {
        struct movie *m = &movies[i];
        struct kosdec_sfd_queue_status state;
        CHECK(!kosdec_sfd_queue_status(m->queue, &state) && !state.ready && !state.borrowed);
        printf("QUEUE %u published=%lu uploads=%u superseded=%lu\n", i,
               (unsigned long)state.published, m->uploads, (unsigned long)state.superseded);
        printf("QUEUE %u decoded=%lu skips=%lu\n", i,
               (unsigned long)kosdec_sfd_player_decoded_pictures(m->parts.title.player),
               (unsigned long)kosdec_sfd_player_skipped_pictures(m->parts.title.player));
        CHECK(kosdec_sfd_player_decoded_pictures(m->parts.title.player) +
            kosdec_sfd_player_skipped_pictures(m->parts.title.player) == pictures);
        CHECK(m->uploads && m->uploads + state.superseded == state.published);
        CHECK(!kosdec_sfd_playback_destroy(&m->parts, 2000));
        free(m->source);
        free(m->queue);
        free(m->area.memory);
        pvr_txr_surface_release(&m->surface);
    }
    CHECK(!kosdec_sfd_system_finish(&system_state));
#if SFD_OIX
    CHECK(!workspace_release(&decoder));
#endif
    CHECK(!audio.starved_frames);
    puts("QUEUE PASS");
#if SFD_OIX
    return 0; /* Restore the original cache mode during late shutdown. */
#else
    for(;;) thd_sleep(500);
#endif
}

/* Copyright (C) 2026 Joseph Black */
#include <kosdec/sfd_queue.h>
#include "audio_link_internal.h"
#include "convert_internal.h"
#include "mpeg_internal.h"
#include "plane_copy.h"
#include "present_internal.h"
#include <kos/irq.h>
#include <kos/genwait.h>
#include <kos/thread.h>
#include <errno.h>

enum { SLOTS = 3, NONE = SLOTS };
struct kosdec_sfd_queue {
    struct kosdec_sfd_system *system;
    struct kosdec_sfd_playback *playback;
    struct kosdec_sfd_present *present;
    enum kosdec_sfd_picture_profile profile;
    struct kosdec_sfd_picture slots[SLOTS];
    struct kosdec_sfd_queue_status status;
    unsigned ready[SLOTS], count, depth, borrowed;
    uint32_t lead_frames;
    uint64_t sample;
    uint64_t due[SLOTS], gate_time, last_due;
    bool waiting, prerender, packed;
};

static size_t slot_bytes(enum kosdec_sfd_picture_profile profile) {
    struct sfd_picture_layout layout = sfd_picture_layout(profile);
    size_t y = (size_t)layout.width * layout.height;
    return y + y / 2 + (layout.coded_height == layout.height ? 0 : y);
}

size_t kosdec_sfd_queue_bytes(enum kosdec_sfd_picture_profile profile) {
    size_t size = slot_bytes(profile);
    return size ? ((sizeof(struct kosdec_sfd_queue) + 31u) & ~(size_t)31) + SLOTS * size : 0;
}

struct kosdec_sfd_queue *kosdec_sfd_queue_init(void *memory, size_t bytes,
    enum kosdec_sfd_picture_profile profile, struct kosdec_sfd_system *system,
    const struct kosdec_sfd_playback_parts *parts) {
    size_t required = kosdec_sfd_queue_bytes(profile);
    if(!memory || (uintptr_t)memory % 32 || !required || bytes < required || !system ||
       !parts || !parts->playback || !parts->title.present)
        return NULL;
    struct kosdec_sfd_queue *q = memory;
    *q = (struct kosdec_sfd_queue){.system = system, .playback = parts->playback,
        .present = parts->title.present, .profile = profile, .depth = 1, .borrowed = NONE};
    return q;
}

int kosdec_sfd_queue_configure(struct kosdec_sfd_queue *q, unsigned depth,
    uint32_t vblank_lead_frames) {
    if(!q || !depth || depth > SLOTS)
        return EINVAL;
    if(q->status.published)
        return EBUSY;
    q->depth = depth;
    q->lead_frames = vblank_lead_frames;
    q->prerender = false;
    return 0;
}

int kosdec_sfd_queue_prerender(struct kosdec_sfd_queue *q, unsigned depth,
    uint32_t lead_frames) {
    int rc = kosdec_sfd_queue_configure(q, depth, lead_frames);
    if(!rc)
        q->prerender = true;
    return rc;
}

/* Only called under the IRQ mask. Keep the oldest ready slot first. */
static unsigned take_ready(struct kosdec_sfd_queue *q) {
    unsigned slot = q->ready[0];
    --q->count;
    for(unsigned i = 0; i < q->count; ++i)
        q->ready[i] = q->ready[i + 1];
    return slot;
}

int kosdec_sfd_queue_pack_yuv420(struct kosdec_sfd_queue *q) {
    if(!q)
        return EINVAL;
    if(q->status.published)
        return EBUSY;
    struct sfd_picture_layout layout = sfd_picture_layout(q->profile);
    if(layout.height != layout.coded_height || (layout.width | layout.height) % 16)
        return ENOTSUP;
    q->packed = true;
    return 0;
}

static uint8_t *slot_data(struct kosdec_sfd_queue *q, unsigned i) {
    return (uint8_t *)q + kosdec_sfd_queue_bytes(q->profile) -
        (SLOTS - i) * slot_bytes(q->profile);
}

static void pack_yuv420(const struct kosdec_sfd_mpeg_frame *f,
    struct sfd_picture_layout layout, void *blocks, unsigned width, unsigned height) {
    uint8_t *dst = blocks;
    unsigned stride = layout.width;
    for(unsigned y = 0; y < layout.height; y += 16) {
        for(unsigned x = 0; x < stride; x += 16) {
            unsigned offset = y * stride / 4 + x / 2;
            dst = sfd_pack_yuv_tile(dst, f->cb + offset, stride / 2);
            dst = sfd_pack_yuv_tile(dst, f->cr + offset, stride / 2);
            const uint8_t *luma = f->y + y * stride + x;
            dst = sfd_pack_yuv_tile(dst, luma, stride);
            dst = sfd_pack_yuv_tile(dst, luma + 8, stride);
            dst = sfd_pack_yuv_tile(dst, luma + stride * 8, stride);
            dst = sfd_pack_yuv_tile(dst, luma + stride * 8 + 8, stride);
        }
        size_t padding = (width - stride) * 24;
        memset(dst, 0, padding);
        dst += padding;
    }
    memset(dst, 0, (height - layout.height) * width * 3 / 2);
}

static int publish(struct kosdec_sfd_queue *q, const struct kosdec_sfd_mpeg_frame *f,
    bool *woke) {
    if(f->profile != q->profile)
        return EINVAL;
    irq_mask_t old = irq_disable();
    unsigned i;
    if(q->count + (q->borrowed != NONE) == SLOTS) {
        /* A burst filled every slot. A loan is never eligible for eviction. */
        i = take_ready(q);
        ++q->status.superseded;
    } else {
        unsigned used = 1u << q->borrowed;
        for(unsigned j = 0; j < q->count; ++j)
            used |= 1u << q->ready[j];
        i = __builtin_ctz(~used);
    }
    irq_restore(old);
    /* Only the producer can assign a free slot. No copy under IRQ mask. */
    struct sfd_picture_layout layout = sfd_picture_layout(f->profile);
    size_t y = (size_t)layout.width * layout.height;
    uint8_t *dst = slot_data(q, i);
    struct kosdec_sfd_picture *pic = q->slots + i;
    pic->queue = q;
    pic->frame = *f;
    if(q->packed) {
        pack_yuv420(f, layout, dst, layout.width, layout.height);
        pic->frame.y = pic->frame.cb = pic->frame.cr = pic->frame.alpha = NULL;
    } else {
        sfd_copy_plane(dst, f->y, y);
        sfd_copy_plane(dst + y, f->cb, y / 4);
        sfd_copy_plane(dst + y + y / 4, f->cr, y / 4);
        if(layout.height != layout.coded_height)
            sfd_copy_plane(dst + y + y / 2, f->alpha, y);
        pic->frame.y = dst;
        pic->frame.cb = dst + y;
        pic->frame.cr = dst + y + y / 4;
        pic->frame.alpha = layout.height == layout.coded_height ? NULL : dst + y + y / 2;
    }
    /* Resolve once on the media owner, before the presenter loan ends.
       The renderer can keep this timestamp after returning the planes. */
    if(q->prerender) {
        sfd_present_queue_clock(q->present, &q->due[i]);
        /* Later untimed pictures cannot retire an earlier gated scene. */
        if(q->due[i] > q->last_due)
            q->last_due = q->due[i];
    }
    old = irq_disable();
    if(q->count == q->depth) {
        take_ready(q);
        ++q->status.superseded;
    }
    pic->serial = ++q->status.published;
    q->ready[q->count++] = i;
    *woke = q->waiting && genwait_wake_cnt(q, 1, 0) > 0;
    irq_restore(old);
    return 0;
}

struct publication {
    struct kosdec_sfd_queue *queue;
    int error;
    unsigned sent;
    bool clocked;
};

/* A long decode can span two display deadlines while the presenter
   still has pictures buffered. Only a later audio sample can admit a
   second one, and that extra preparation must never evict a picture. */
static void pull_due(struct publication *turn, uint32_t lead, bool advanced) {
    struct kosdec_sfd_queue *q = turn->queue;
    if(turn->error || turn->sent == 2)
        return;
    if(turn->sent && (!advanced || !q->prerender || !lead || q->depth < 2))
        return;
    if(lead && q->prerender) {
        /* Preparing a future picture must not evict a queued one. The
           renderer can only free space between this snapshot and publish.
           Still pull at the actual deadline so a stalled renderer cannot
           hold up audio or prevent catch-up. */
        irq_disable_scoped();
        if(q->count == q->depth || q->count + (q->borrowed != NONE) == SLOTS) {
            if(turn->sent)
                return;
            lead = 0;
        }
    }
    struct kosdec_sfd_mpeg_frame f;
    enum kosdec_sfd_present_result r = sfd_present_pull_ahead(q->present, &f, lead);
    if(r == KOSDEC_SFD_PRESENT_FRAME || r == KOSDEC_SFD_PRESENT_UNTIMED) {
        bool woke = false;
        turn->error = publish(q, &f, &woke);
        if(kosdec_sfd_present_release(q->present) != KOSDEC_SFD_PRESENT_OK)
            turn->error = EIO;
        ++turn->sent;
        /* Let a sleeping renderer run before we decode more macroblocks.
           The presenter loan and the IRQ mask have both been released. */
        if(woke)
            thd_pass();
    } else if(r != KOSDEC_SFD_PRESENT_EARLY && r != KOSDEC_SFD_PRESENT_EMPTY &&
              r != KOSDEC_SFD_PRESENT_NO_CLOCK && r != KOSDEC_SFD_PRESENT_PAUSED)
        turn->error = EIO;
}

static void sample_due(void *context, uint64_t frames) {
    struct publication *turn = context;
    bool advanced;
    {
        irq_disable_scoped();
        advanced = frames > turn->queue->sample;
        turn->queue->sample = frames;
        if(turn->queue->prerender)
            turn->queue->gate_time = frames;
    }
    /* Only the gated path can prepare early outside a VBlank visit. */
    turn->clocked = true;
    pull_due(turn, turn->queue->prerender ? turn->queue->lead_frames : 0, advanced);
}

uint64_t kosdec_sfd_queue_audio_position(const struct kosdec_sfd_queue *q) {
    irq_disable_scoped();
    return q ? q->sample : 0;
}

int kosdec_sfd_queue_visit(void *context, bool vblank) {
    struct kosdec_sfd_queue *q = context;
    if(!q || irq_inside_int()) {
        errno = q ? EPERM : EINVAL;
        return -1;
    }
    if(q->status.error) {
        errno = q->status.error;
        return -1;
    }
    if(q->status.finished)
        return 0;
    struct publication turn = {.queue = q};
    int error = sfd_system_service_queued(q->system, q->playback, sample_due, &turn);
    if(!error) {
        bool ahead = q->prerender ? turn.clocked : vblank;
        pull_due(&turn, ahead ? q->lead_frames : 0, false);
        error = turn.error;
    }
    bool done = !error && kosdec_sfd_playback_finished(q->playback);
    /* A final loan can outlive the last sound sample. Let the field
       clock advance through its deadline before retiring the worker. */
    uint64_t now = q->prerender ? sfd_present_queue_clock(q->present, NULL) : 0;
    irq_mask_t old = irq_disable();
    if(q->prerender) {
        q->gate_time = now;
        done = done && now >= q->last_due;
    }
    q->status.finished = done;
    q->status.error = error;
    if(q->waiting && (done || error))
        genwait_wake_cnt(q, 1, 0);
    irq_restore(old);
    if(error)
        errno = error;
    return error ? -1 : 0;
}

int kosdec_sfd_queue_wait(struct kosdec_sfd_queue *q, unsigned timeout_ms) {
    if(!q || !timeout_ms)
        return EINVAL;
    if(irq_inside_int())
        return EPERM;
    /* Keep the empty check and wait registration atomic with publication.
       Only the renderer can remove the last ready picture. */
    irq_disable_scoped();
    if(q->borrowed != NONE || q->waiting)
        return EBUSY;
    if(!q->count && !q->status.finished && !q->status.error) {
        q->waiting = true;
        int rc = genwait_wait(q, "SFD picture", timeout_ms);
        q->waiting = false;
        if(rc < 0)
            return errno == EAGAIN ? ETIMEDOUT : errno;
    }
    return q->count ? 0 : q->status.error;
}

int kosdec_sfd_queue_acquire(struct kosdec_sfd_queue *q, struct kosdec_sfd_picture *out) {
    if(!q || !out)
        return EINVAL;
    irq_disable_scoped();
    if(q->borrowed != NONE)
        return EBUSY;
    if(!q->count)
        return q->status.error ? q->status.error : EAGAIN;
    q->borrowed = take_ready(q);
    *out = q->slots[q->borrowed];
    return 0;
}

static bool live(const struct kosdec_sfd_picture *pic) {
    return pic && pic->queue && pic->queue->borrowed != NONE &&
        pic->queue->slots[pic->queue->borrowed].serial == pic->serial;
}

int kosdec_sfd_picture_yuv420_view(const struct kosdec_sfd_picture *pic,
    const void **blocks, size_t *bytes) {
    if(!blocks || !bytes || !live(pic))
        return EINVAL;
    struct kosdec_sfd_queue *q = pic->queue;
    if(!q->packed)
        return ENOTSUP;
    *blocks = slot_data(q, q->borrowed);
    *bytes = slot_bytes(q->profile);
    return 0;
}

int kosdec_sfd_picture_gate(const struct kosdec_sfd_picture *pic, uint32_t catch_up_frames,
    struct kosdec_sfd_display_gate *out) {
    irq_disable_scoped();
    if(!out || !live(pic) || !pic->queue->prerender)
        return EINVAL;
    const struct kosdec_sfd_queue *q = pic->queue;
    *out = (struct kosdec_sfd_display_gate){q, q->due[q->borrowed], catch_up_frames};
    return 0;
}

bool kosdec_sfd_display_ready(unsigned fields, void *context) {
    const struct kosdec_sfd_display_gate *gate = context;
    irq_disable_scoped();
    uint64_t now = gate->queue->gate_time;
    if(now == UINT64_MAX)
        return true;
    if(now < gate->due)
        return false;
    /* Never add a second field if the picture is already falling behind. */
    return fields != 1 || now - gate->due >= gate->catch_up_frames;
}

int kosdec_sfd_queue_release(struct kosdec_sfd_picture *pic) {
    irq_disable_scoped();
    if(!live(pic))
        return EINVAL;
    pic->queue->borrowed = NONE;
    *pic = (struct kosdec_sfd_picture){0};
    return 0;
}

int kosdec_sfd_queue_status(const struct kosdec_sfd_queue *q, struct kosdec_sfd_queue_status *out) {
    if(!q || !out)
        return EINVAL;
    irq_disable_scoped();
    *out = q->status;
    out->ready = q->count != 0;
    out->borrowed = q->borrowed != NONE;
    return 0;
}

int kosdec_sfd_picture_rgb565(const struct kosdec_sfd_picture *pic, uint16_t *pixels,
    size_t stride, size_t capacity) {
    if(!live(pic) || !pixels)
        return EINVAL;
    if(pic->queue->packed)
        return ENOTSUP;
    const struct kosdec_sfd_mpeg_frame *frame = &pic->queue->slots[pic->queue->borrowed].frame;
    struct sfd_picture_layout layout = sfd_picture_layout(frame->profile);
    if(stride < layout.width || stride > capacity / layout.height)
        return ENOSPC;
    sfd_rgb565_frame(frame, pixels, stride, NULL);
    return 0;
}

int kosdec_sfd_picture_yuv420(const struct kosdec_sfd_picture *pic, void *blocks,
    unsigned width, unsigned height, size_t bytes) {
    if(!live(pic) || !blocks || (uintptr_t)blocks % 32 || width > 1024 || height > 1024 ||
       width % 16 || height % 16)
        return EINVAL;
    const struct kosdec_sfd_mpeg_frame *f = &pic->queue->slots[pic->queue->borrowed].frame;
    struct sfd_picture_layout layout = sfd_picture_layout(f->profile);
    if(width < layout.width || height < layout.height || bytes < width * height * 3 / 2)
        return ENOSPC;
    if(pic->queue->packed)
        return ENOTSUP;
    pack_yuv420(f, layout, blocks, width, height);
    return 0;
}

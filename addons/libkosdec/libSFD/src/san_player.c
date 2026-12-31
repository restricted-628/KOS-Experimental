/* Copyright (C) 2026 Joseph Black */
#include <kosdec/san_player.h>

int kosdec_san_palette(unsigned bank) {
    return pvr_image_mask_palette(bank);
}

static int poll_slot(struct kosdec_san_slot *s) {
    if(s->request) {
        pvr_txr_request_status_t status;
        if(pvr_txr_request_get_status(s->request, &status) < 0)
            return errno;
        if(status.state == PVR_TXR_REQUEST_DMA || status.state == PVR_TXR_REQUEST_CONVERTING)
            return 0;
        if(pvr_txr_request_destroy(s->request) < 0)
            return errno;
        s->request = NULL;
        if(status.result || status.state != PVR_TXR_REQUEST_COMPLETE ||
           status.completed_macroblocks != s->source->color_bytes / 384)
            return status.result ? status.result : EIO;
        s->ready = true;
    }
    if(s->ticket.id) {
        pvr_render_stage_t stage;
        if(pvr_render_ticket_get_stage(&s->ticket, &stage) < 0)
            return errno;
        if(stage >= PVR_RENDER_STAGE_COMPLETE)
            s->ticket = (pvr_render_ticket_t){0};
    }
    return 0;
}

int kosdec_san_update(const struct kosdec_san *animation, uint64_t tick,
    pvr_image_repeat_t repeat, struct kosdec_san_slot *slots, size_t count,
    struct kosdec_san_slot **selected) {
    if(!selected)
        return EINVAL;
    *selected = NULL;
    if(!animation || !animation->count || !slots || !count ||
       (unsigned)repeat > PVR_IMAGE_PING_PONG)
        return EINVAL;
    if(animation->blend != KOSDEC_SAN_OPAQUE && animation->blend != KOSDEC_SAN_TRANSLUCENT &&
       animation->blend != KOSDEC_SAN_ADDITIVE && animation->blend != KOSDEC_SAN_ALPHA256)
        return ENOTSUP;
    if(!!animation->mask_bytes != (animation->blend == KOSDEC_SAN_ALPHA256))
        return ENOTSUP;
    uint32_t frame = pvr_image_frame(animation->count, tick, repeat);
    struct kosdec_san_slot *idle = NULL, *match = NULL;
    bool converting = false;
    for(size_t i = 0; i < count; ++i) {
        struct kosdec_san_slot *s = &slots[i];
        int error = poll_slot(s);
        if(error)
            return error;
        if(s->request) {
            converting = true;
            continue;
        }
        if(s->ticket.id)
            continue;
        if(s->ready && s->source == animation && s->ordinal == frame)
            match = s;
        if(!s->sampled && (!idle || !s->ready))
            idle = s;
    }
    if(match) {
        *selected = match;
        return 0;
    }
    if(!idle || converting)
        return EAGAIN;
    idle->ready = false;
    int error = kosdec_san_upload_async(animation, frame, idle->color, idle->mask, &idle->request);
    if(error)
        return error == EBUSY ? EAGAIN : error;
    idle->source = animation;
    idle->ordinal = frame;
    return EAGAIN;
}

int kosdec_san_sample(struct kosdec_san_slot *slot) {
    if(!slot || !slot->ready || slot->ticket.id)
        return EINVAL;
    slot->sampled = true;
    return 0;
}

int kosdec_san_draw(struct kosdec_san_slot *s, unsigned bank,
    pvr_filter_mode_t filter, const pvr_image_point_t *points, size_t quads,
    size_t *submitted) {
    if(submitted)
        *submitted = 0;
    if(!s || !s->ready || s->ticket.id || (s->mask && bank > 3))
        return EINVAL;
    const pvr_txr_surface_t *c = s->color;
    uint32_t format = pvr_txr_surface_pvr_format(c);
    if(format == UINT32_MAX)
        return EINVAL;
    if(c->layout == PVR_TXR_SURFACE_STRIDE && pvr_txr_get_stride() != c->width)
        return EINVAL;
    pvr_image_view_t color = {c->vram, format,
        pvr_image_extent(c->width), pvr_image_extent(c->height)};
    pvr_image_view_t mask = {0};
    if(s->mask)
        mask = (pvr_image_view_t){s->mask->vram, PVR_TXRFMT_PAL8BPP | PVR_TXRFMT_8BPP_PAL(bank),
                                   s->mask->width, s->mask->height};
    pvr_image_blend_t mode = s->mask ? PVR_IMAGE_MASKED :
        s->source->blend == KOSDEC_SAN_ADDITIVE ? PVR_IMAGE_ADDITIVE :
        s->source->blend == KOSDEC_SAN_TRANSLUCENT ? PVR_IMAGE_TRANSLUCENT : PVR_IMAGE_OPAQUE;
    pvr_image_batch_t batch;
    int error = pvr_image_prepare(&batch, &color, s->mask ? &mask : NULL, mode, filter, 1);
    if(error)
        return error;
    size_t written;
    error = pvr_image_draw(&batch, points, quads, &written);
    if(written)
        s->sampled = true;
    if(submitted)
        *submitted = written;
    return error;
}

int kosdec_san_submitted(struct kosdec_san_slot *slots, size_t count,
    const pvr_render_ticket_t *ticket) {
    if(!slots || !count || !ticket || !ticket->id)
        return EINVAL;
    for(size_t i = 0; i < count; ++i) {
        if(slots[i].sampled) {
            slots[i].ticket = *ticket;
            slots[i].sampled = false;
        }
    }
    return 0;
}

int kosdec_san_drain(struct kosdec_san_slot *slots, size_t count) {
    if(!slots || !count)
        return EINVAL;
    bool busy = false;
    for(size_t i = 0; i < count; ++i) {
        struct kosdec_san_slot *s = &slots[i];
        int error = poll_slot(s);
        if(error)
            return error;
        if(s->sampled || s->ticket.id || s->request)
            busy = true;
        else {
            s->ready = false;
            s->source = NULL;
        }
    }
    return busy ? EBUSY : 0;
}

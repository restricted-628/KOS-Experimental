/* Copyright (C) 2026 Joseph Black */
#ifndef KOSDEC_SAN_PLAYER_H
#define KOSDEC_SAN_PLAYER_H
#include <kosdec/san_pvr.h>
#include <dc/pvr_image.h>
#include <dc/pvr_image_sequence.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One slot per independently allocated surface pair. Zero-initialize and
   assign color and optional mask. Preserve these pointers until drained.
   Use separate slots to overlap conversion with an in-flight render. */
struct kosdec_san_slot {
    const pvr_txr_surface_t *color, *mask;
    pvr_txr_request_t *request;
    pvr_render_ticket_t ticket;
    const struct kosdec_san *source;
    uint32_t ordinal;
    bool ready, sampled;
};

/* All operations return zero or positive errno. Single scene owner. Call
   once at setup for a reserved ARGB8888 PAL8 bank in a presorted scene. */
int kosdec_san_palette(unsigned bank);

/* Poll every slot, then select or start converting the desired frame.
   EAGAIN means poll again, including while the converter is busy. Keep
   animation, input and slot storage alive until drain succeeds. */
int kosdec_san_update(const struct kosdec_san *animation, uint64_t tick,
    pvr_image_repeat_t repeat, struct kosdec_san_slot *slots, size_t count,
    struct kosdec_san_slot **selected);

/* Append arbitrary four-corner windows to buffered lists. Even partial
   submission requires a ticket. For a custom renderer, call sample before
   submitting geometry that uses slot->color or slot->mask. */
int kosdec_san_draw(struct kosdec_san_slot *slot, unsigned bank,
    pvr_filter_mode_t filter, const pvr_image_point_t *points, size_t quads,
    size_t *submitted);
int kosdec_san_sample(struct kosdec_san_slot *slot);

/* After successful scene finish, give all sampled slots the actual ticket.
   Uncertain submissions must stay pinned until recovered. */
int kosdec_san_submitted(struct kosdec_san_slot *slots, size_t count,
    const pvr_render_ticket_t *ticket);

/* EBUSY while any request, unticketed draw or render is outstanding.
   On success the caller may release surfaces or reuse the slots. */
int kosdec_san_drain(struct kosdec_san_slot *slots, size_t count);

#ifdef __cplusplus
}
#endif
#endif

/* Copyright (C) 2026 Joseph Black */
#ifndef KOSDEC_SFD_QUEUE_H
#define KOSDEC_SFD_QUEUE_H
#include <kosdec/sfd_playback.h>
#include <kosdec/sfd_system.h>

#ifdef __cplusplus
extern "C" {
#endif

struct kosdec_sfd_queue;
struct kosdec_sfd_picture {
    struct kosdec_sfd_mpeg_frame frame;
    uint64_t serial;
    struct kosdec_sfd_queue *queue;
};
struct kosdec_sfd_queue_status {
    uint64_t published, superseded;
    int error;
    bool ready, borrowed, finished;
};

/* One media owner and one renderer. Three main-RAM slots let the decoder
   publish while the renderer owns a picture. Use an unmanaged CPU presenter.
   Keep the measured, 32-byte aligned span disjoint from all movie storage
   and alive through producer join and final release. */
size_t kosdec_sfd_queue_bytes(enum kosdec_sfd_picture_profile profile);
struct kosdec_sfd_queue *kosdec_sfd_queue_init(void *memory, size_t bytes,
    enum kosdec_sfd_picture_profile profile, struct kosdec_sfd_system *system,
    const struct kosdec_sfd_playback_parts *parts);

/* Optional before starting either owner. Default 1 keeps only the newest
   due picture. Depth 2 or 3 delivers a short burst oldest first, using the
   same three slots. A loan occupies one slot. Overflow evicts the oldest
   waiting picture without blocking audio.
   A nonzero lead allows early publication on VBlank visits only, in
   audio source sample frames. Use zero (default) for strict PTS. This
   does not advance the clock. Returns zero or positive errno. */
int kosdec_sfd_queue_configure(struct kosdec_sfd_queue *, unsigned depth,
    uint32_t vblank_lead_frames);

/* Opt into early preparation for an unlinked, adaptive audio-clock movie
   instead of queue_configure. Set the lead in source sample frames before
   starting either owner. Every early picture needs a display gate below.
   Early preparation uses only free slots within the configured depth.
   At depth 2 or 3 with positive lead, an advancing audio checkpoint
   can prepare a second picture per visit if a slot remains free.
   When full, the producer pulls at the real deadline and can still replace
   a waiting picture. Keep servicing the queue until the last flip. */
int kosdec_sfd_queue_prerender(struct kosdec_sfd_queue *, unsigned depth,
    uint32_t lead_frames);

/* Before starting either owner, opt into opaque YUV420 macroblock slots.
   Media visits require the normal SH-4 FPU mode (PR = SZ = 0).
   Returns ENOTSUP for alpha or partial macroblocks, EBUSY after publication.
   The acquired frame retains its timing, profile and index. Its plane
   pointers are NULL. Use the view below in place of the conversion helpers. */
int kosdec_sfd_queue_pack_yuv420(struct kosdec_sfd_queue *);

/* Borrow exact-size PVR YUV420 input in 32-byte aligned RAM. Keep the
   picture loan until the transfer retires. No additional padding or copy.
   Returns ENOTSUP for planar queues and EINVAL for expired loans. */
int kosdec_sfd_picture_yuv420_view(const struct kosdec_sfd_picture *pic,
    const void **blocks, size_t *bytes);

/* Copy the timing of a live loan before releasing it. Keep this record
   and the queue alive through DISPLAYED or explicit gate removal. For a
   30 fps movie on a 60 Hz display, catch_up_frames is how far behind
   audio the picture must be to allow consecutive one-field flips.
   Zero disables the two-field preference. Units are source samples. */
struct kosdec_sfd_display_gate {
    const struct kosdec_sfd_queue *queue;
    uint64_t due;
    uint32_t catch_up_frames;
};
int kosdec_sfd_picture_gate(const struct kosdec_sfd_picture *, uint32_t catch_up_frames,
    struct kosdec_sfd_display_gate *out);
/* Pass to pvr_scene_set_present_gate with the timing record as context. */
bool kosdec_sfd_display_ready(unsigned fields, void *context);

/* Pass as the callback to kosdec_adx_auto_start. Also callable once per
   title from a shared media owner. Returns -1 with errno on failure. */
int kosdec_sfd_queue_visit(void *queue, bool vblank);

/* Latest qualified adaptive audio checkpoint in source frames, or zero
   before the first sample. Safe on the renderer while the worker decodes.
   Unlinked audio-clock playback only. This snapshot can lag the device. */
uint64_t kosdec_sfd_queue_audio_position(const struct kosdec_sfd_queue *queue);

/* Optional wait for a dedicated renderer thread with one movie. The media
   owner must run independently. A positive timeout in milliseconds bounds
   the wait. Zero return means a picture or clean completion. Read status
   again or acquire normally. Returns ETIMEDOUT, EBUSY for a live loan or
   waiter, or another positive errno on failure. Never call from an IRQ.
   The queue must outlive both threads, including any wait. */
int kosdec_sfd_queue_wait(struct kosdec_sfd_queue *queue, unsigned timeout_ms);

/* Acquire the next published picture. EAGAIN means no new picture, EBUSY a
   previous loan. A newer publication replaces only an unclaimed picture.
   Release after the last CPU or DMA read of the planes. A VRAM texture
   used by a scene has its own independent render ticket. All three
   functions return zero or positive errno. */
int kosdec_sfd_queue_acquire(struct kosdec_sfd_queue *, struct kosdec_sfd_picture *);
int kosdec_sfd_queue_release(struct kosdec_sfd_picture *);
int kosdec_sfd_queue_status(const struct kosdec_sfd_queue *, struct kosdec_sfd_queue_status *);
/* Pack the visible Y, Cb and Cr planes for pvr_txr_surface_yuv_upload_async
   with PVR_TXR_YUV420. Supply 32-byte aligned, disjoint storage of at least
   width * height * 3 / 2 bytes. Dimensions are multiples of 16, up to 1024.
   Extra macroblocks are cleared. Use visible UV bounds. Alpha stays separate.
   On SH-4 enter in the normal KOS FPU mode (PR = SZ = 0).
   The loan can end after packing. Retain blocks through DMA retirement. */
int kosdec_sfd_picture_yuv420(const struct kosdec_sfd_picture *, void *blocks,
    unsigned width, unsigned height, size_t bytes);
/* Convert a borrowed frame to linear RGB565. Stride and capacity in
   pixels. Destination must be disjoint from the picture. */
int kosdec_sfd_picture_rgb565(const struct kosdec_sfd_picture *, uint16_t *pixels,
    size_t stride, size_t capacity);
#ifdef __cplusplus
}
#endif
#endif

/* Copyright (C) 2026 Joseph Black */
#include <kosdec/sfd_queue.h>
#include "../src/present_internal.h"
#include "../src/audio_link_internal.h"
#include <kos/irq.h>
#include <kos/genwait.h>
#include <kos/thread.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { Y = 256 * 256 };
static enum kosdec_sfd_picture_profile mock_profile = KOSDEC_SFD_PICTURE_FULL_ALPHA;
static _Alignas(32) uint8_t y[Y], cb[Y / 4], cr[Y / 4], alpha[Y];
static unsigned sequence, releases, expected_lead;
static int masked;
static bool in_irq;
int irq_inside_int(void) { return in_irq; }
irq_mask_t irq_disable(void) { assert(!masked); masked = 1; return 0; }
void irq_restore(irq_mask_t old) { assert(masked && !old); masked = 0; }

static enum { TIMEOUT, PICTURE, FINISH, FAILURE } wake;
static void *sleeper;
static unsigned yields;

int genwait_wake_cnt(const void *object, int count, int error) {
    assert(masked && object == sleeper && count == 1 && !error);
    sleeper = NULL;
    return 1;
}

int genwait_wait(void *object, const char *message, unsigned timeout) {
    /* Simulate the other owner running after atomic wait registration. */
    assert(masked && message && timeout == 50 && !sleeper);
    if(wake == TIMEOUT) {
        errno = EAGAIN;
        return -1;
    }
    sleeper = object;
    irq_restore(0);
    assert(kosdec_sfd_queue_wait(object, 50) == EBUSY);
    assert(kosdec_sfd_queue_visit(object, false) == (wake == FAILURE ? -1 : 0));
    assert(!sleeper);
    irq_disable();
    return 0;
}

void thd_pass(void) {
    assert(!masked && !sleeper && wake == PICTURE && releases);
    ++yields;
}

static bool checkpoints, wait_until_field;
static unsigned pulls;
static bool prerender, long_decode;
static uint64_t sample_time, deadline;

uint64_t sfd_present_queue_clock(const struct kosdec_sfd_present *p, uint64_t *due) {
    assert(p && prerender && !masked);
    if(due)
        *due = deadline;
    return sample_time;
}

int sfd_system_service_queued(struct kosdec_sfd_system *system,
    struct kosdec_sfd_playback *p, void (*sample)(void *, uint64_t), void *context) {
    assert(system && p && !masked);
    if(wake == FAILURE)
        return EIO;
    ++sequence;
    if(prerender && wake == PICTURE)
        sample(context, sample_time);
    if(long_decode) {
        unsigned before = pulls;
        sample(context, sample_time);
        assert(pulls == before);
        sample(context, ++sample_time);
        sample(context, ++sample_time);
    }
    if(checkpoints) {
        unsigned before = releases;
        sample(context, 100);
        sample(context, 200);
        sample(context, 300);
        assert(releases == before + !wait_until_field);
    }
    return 0;
}

bool kosdec_sfd_playback_finished(const struct kosdec_sfd_playback *p) {
    assert(p && !masked);
    return sequence == 5;
}

enum kosdec_sfd_present_result sfd_present_pull_ahead(struct kosdec_sfd_present *p,
    struct kosdec_sfd_mpeg_frame *out, uint32_t lead) {
    if(wake == FINISH)
        return KOSDEC_SFD_PRESENT_EMPTY;
    ++pulls;
    if(checkpoints && !lead && (wait_until_field || pulls == 1))
        return KOSDEC_SFD_PRESENT_EARLY;
    assert(lead == expected_lead);
    assert(p && !masked);
    if(prerender && deadline > sample_time + lead)
        return KOSDEC_SFD_PRESENT_EARLY;
    memset(y, sequence, Y);
    y[8] = 21;
    y[8 * 256] = 22;
    y[8 * 256 + 8] = 23;
    y[16 * 256] = 24;
    memset(cb, 128, Y / 4);
    memset(cr, 129, Y / 4);
    memset(alpha, 255 - sequence, Y);
    *out = (struct kosdec_sfd_mpeg_frame){.profile = mock_profile,
        .index = sequence, .y = y, .cb = cb, .cr = cr,
        .alpha = mock_profile == KOSDEC_SFD_PICTURE_FULL_ALPHA ? alpha : NULL};
    return KOSDEC_SFD_PRESENT_FRAME;
}

enum kosdec_sfd_present_result kosdec_sfd_present_release(struct kosdec_sfd_present *p) {
    assert(p && !masked);
    memset(y, 0, Y);
    memset(alpha, 0, Y);
    ++releases;
    return KOSDEC_SFD_PRESENT_OK;
}

int main(void) {
    struct kosdec_sfd_system system = {0};
    struct kosdec_sfd_playback_parts parts = {0};
    parts.playback = (void *)&parts;
    parts.title.present = (void *)&system;
    enum kosdec_sfd_picture_profile profile = KOSDEC_SFD_PICTURE_FULL_ALPHA;
    size_t bytes = kosdec_sfd_queue_bytes(profile);
    void *memory = aligned_alloc(32, bytes);
    assert(!kosdec_sfd_queue_init(memory, bytes - 1, profile, &system, &parts));
    struct kosdec_sfd_queue *q = kosdec_sfd_queue_init(memory, bytes, profile, &system, &parts);
    const void *view;
    size_t length;
    struct kosdec_sfd_picture first, next;
    assert(kosdec_sfd_queue_pack_yuv420(NULL) == EINVAL);
    assert(kosdec_sfd_queue_pack_yuv420(q) == ENOTSUP);
    assert(q && kosdec_sfd_queue_acquire(q, &first) == EAGAIN);
    assert(!kosdec_sfd_queue_visit(q, true) && !kosdec_sfd_queue_acquire(q, &first));
    assert(kosdec_sfd_picture_yuv420_view(&first, &view, &length) == ENOTSUP);
    struct kosdec_sfd_picture stale = first;
    struct kosdec_sfd_display_gate gate;
    assert(kosdec_sfd_picture_gate(&first, 256, &gate) == EINVAL);
    for(unsigned i = 0; i < 6; ++i)
        assert(!kosdec_sfd_queue_visit(q, false));
    assert(releases == 5 && first.frame.y[Y-1] == 1 && first.frame.alpha[Y-1] == 254);
    assert(kosdec_sfd_queue_acquire(q, &next) == EBUSY);
    assert(!kosdec_sfd_queue_release(&first) && !kosdec_sfd_queue_acquire(q, &next));
    assert(kosdec_sfd_queue_release(&stale) == EINVAL);
    assert(next.frame.index == 5 && next.frame.y[0] == 5 && next.frame.alpha[0] == 250);
    assert(next.frame.cb[Y/4-1] == 128 && next.frame.cr[Y/4-1] == 129);
    static _Alignas(32) uint8_t blocks[272 * 272 * 3 / 2];
    memset(blocks, 0xff, sizeof(blocks));
    assert(kosdec_sfd_picture_yuv420(&next, blocks, 272, 272, sizeof(blocks)-1) == ENOSPC);
    assert(kosdec_sfd_picture_yuv420(&next, blocks + 1, 256, 256, sizeof(blocks)-1) == EINVAL);
    assert(!kosdec_sfd_picture_yuv420(&next, blocks, 272, 272, sizeof(blocks)));
    assert(blocks[0] == 128 && blocks[64] == 129 && blocks[128] == 5);
    assert(blocks[192] == 21 && blocks[256] == 22 && blocks[320] == 23);
    assert(!blocks[16 * 384] && blocks[17 * 384 + 128] == 24 && !blocks[sizeof(blocks)-1]);
    static uint16_t pixels[Y];
    assert(kosdec_sfd_picture_rgb565(&stale, pixels, 256, Y) == EINVAL);
    assert(kosdec_sfd_picture_rgb565(&next, pixels, 256, Y - 1) == ENOSPC);
    assert(!kosdec_sfd_picture_rgb565(&next, pixels, 256, Y));
    assert(!kosdec_sfd_queue_release(&next) && kosdec_sfd_queue_release(&next) == EINVAL);
    struct kosdec_sfd_queue_status state;
    assert(!kosdec_sfd_queue_status(q, &state) && state.finished && !state.borrowed && !state.ready);
    assert(!masked && state.published == 5 && state.superseded == 3);
    /* An ordered burst must survive the producer finishing before the
       renderer wakes up. Overflow evicts only the oldest waiting picture. */
    sequence = releases = 0;
    q = kosdec_sfd_queue_init(memory, bytes, profile, &system, &parts);
    assert(kosdec_sfd_queue_configure(q, 0, 0) == EINVAL);
    assert(kosdec_sfd_queue_configure(q, 4, 0) == EINVAL);
    assert(!kosdec_sfd_queue_configure(q, 3, 256));
    expected_lead = 256;
    assert(!kosdec_sfd_queue_visit(q, true));
    expected_lead = 0;
    for(unsigned i = 1; i < 4; ++i)
        assert(!kosdec_sfd_queue_visit(q, false));
    assert(kosdec_sfd_queue_configure(q, 1, 0) == EBUSY);
    assert(!kosdec_sfd_queue_acquire(q, &first) && first.serial == 2);
    assert(!kosdec_sfd_queue_visit(q, false));
    assert(first.frame.y[0] == 2 && !kosdec_sfd_queue_release(&first));
    assert(!kosdec_sfd_queue_status(q, &state) && state.finished && state.ready);
    assert(state.published == 5 && state.superseded == 2 && releases == 5);
    for(unsigned i = 4; i <= 5; ++i) {
        assert(!kosdec_sfd_queue_acquire(q, &next) && next.serial == i);
        assert(next.frame.y[0] == i && !kosdec_sfd_queue_release(&next));
    }
    assert(kosdec_sfd_queue_acquire(q, &next) == EAGAIN && !masked);

    sequence = releases = 0;
    q = kosdec_sfd_queue_init(memory, bytes, profile, &system, &parts);
    assert(!kosdec_sfd_queue_configure(q, 2, 0));
    for(unsigned i = 0; i < 3; ++i)
        assert(!kosdec_sfd_queue_visit(q, false));
    assert(!kosdec_sfd_queue_acquire(q, &next) && next.serial == 2);
    assert(!kosdec_sfd_queue_release(&next));
    assert(!kosdec_sfd_queue_acquire(q, &next) && next.serial == 3);
    assert(!kosdec_sfd_queue_release(&next));
    sequence = releases = pulls = 0;
    checkpoints = true;
    q = kosdec_sfd_queue_init(memory, bytes, profile, &system, &parts);
    assert(!kosdec_sfd_queue_configure(q, 3, 256));
    assert(!kosdec_sfd_queue_audio_position(q));
    assert(!kosdec_sfd_queue_visit(q, true));
    assert(releases == 1 && pulls == 2 && kosdec_sfd_queue_audio_position(q) == 300);
    assert(!kosdec_sfd_queue_acquire(q, &first) && first.serial == 1);
    wait_until_field = true;
    expected_lead = 256;
    assert(!kosdec_sfd_queue_visit(q, true));
    assert(releases == 2 && pulls == 6 && first.frame.y[0] == 1);
    assert(!kosdec_sfd_queue_release(&first));
    assert(!kosdec_sfd_queue_acquire(q, &next) && next.serial == 2);
    assert(!kosdec_sfd_queue_release(&next));
    checkpoints = false;
    expected_lead = sequence = releases = 0;
    q = kosdec_sfd_queue_init(memory, bytes, profile, &system, &parts);
    assert(kosdec_sfd_queue_wait(NULL, 50) == EINVAL);
    assert(kosdec_sfd_queue_wait(q, 0) == EINVAL);
    in_irq = true;
    assert(kosdec_sfd_queue_wait(q, 50) == EPERM);
    in_irq = false;
    assert(kosdec_sfd_queue_wait(q, 50) == ETIMEDOUT && !masked);
    wake = PICTURE;
    assert(!kosdec_sfd_queue_wait(q, 50) && yields == 1 && releases == 1);
    assert(!kosdec_sfd_queue_wait(q, 50) && yields == 1);
    assert(!kosdec_sfd_queue_acquire(q, &next));
    assert(kosdec_sfd_queue_wait(q, 50) == EBUSY);
    assert(!kosdec_sfd_queue_release(&next));
    sequence = 4;
    wake = FINISH;
    assert(!kosdec_sfd_queue_wait(q, 50) && yields == 1);
    assert(!kosdec_sfd_queue_status(q, &state) && state.finished && !state.ready);
    assert(!kosdec_sfd_queue_wait(q, 50));
    q = kosdec_sfd_queue_init(memory, bytes, profile, &system, &parts);
    wake = FAILURE;
    assert(kosdec_sfd_queue_wait(q, 50) == EIO && yields == 1);
    assert(kosdec_sfd_queue_wait(q, 50) == EIO && !masked);
    /* Prepare between fields, then reuse the same slot while the previous
       scene is still awaiting its flip. Keep timestamps wider than 32 bits. */
    sequence = releases = pulls = 0;
    wake = PICTURE;
    prerender = true;
    sample_time = UINT32_MAX - 128;
    deadline = sample_time + 1024;
    expected_lead = 1024;
    q = kosdec_sfd_queue_init(memory, bytes, profile, &system, &parts);
    assert(kosdec_sfd_queue_prerender(q, 4, expected_lead) == EINVAL);
    assert(!kosdec_sfd_queue_prerender(q, 3, expected_lead));
    assert(!kosdec_sfd_queue_visit(q, false) && pulls == 1);
    assert(kosdec_sfd_queue_prerender(q, 1, 0) == EBUSY);
    assert(!kosdec_sfd_queue_acquire(q, &first));
    assert(!kosdec_sfd_picture_gate(&first, 256, &gate) && gate.due == deadline);
    stale = first;
    assert(!kosdec_sfd_queue_release(&first));
    assert(!kosdec_sfd_display_ready(2, &gate));
    sample_time = deadline;
    deadline += 1024;
    assert(!kosdec_sfd_queue_visit(q, false));
    assert(!kosdec_sfd_queue_acquire(q, &next) && next.frame.y == stale.frame.y);
    assert(kosdec_sfd_picture_gate(&stale, 256, &gate) == EINVAL);
    struct kosdec_sfd_display_gate second;
    assert(!kosdec_sfd_picture_gate(&next, 0, &second) && second.due == deadline);
    assert(!kosdec_sfd_queue_release(&next));
    in_irq = true;
    assert(kosdec_sfd_display_ready(2, &gate) && !kosdec_sfd_display_ready(1, &gate));
    assert(!kosdec_sfd_display_ready(2, &second));
    in_irq = false;
    /* An untimed picture must not erase a pending scene's deadline. */
    uint64_t final_due = deadline;
    deadline = 0;
    sample_time += 255;
    assert(!kosdec_sfd_queue_visit(q, false) && !kosdec_sfd_display_ready(1, &gate));
    assert(!kosdec_sfd_queue_acquire(q, &next) && !kosdec_sfd_queue_release(&next));
    wake = FINISH;
    ++sample_time;
    assert(!kosdec_sfd_queue_visit(q, false) && kosdec_sfd_display_ready(1, &gate));
    /* Audio is exhausted. The final rendered scene still needs field ticks. */
    assert(!kosdec_sfd_queue_visit(q, true) && sequence == 5);
    assert(!kosdec_sfd_queue_status(q, &state) && !state.finished);
    sequence = 4;
    sample_time = final_due;
    assert(!kosdec_sfd_queue_visit(q, true) && kosdec_sfd_display_ready(1, &second));
    assert(!kosdec_sfd_queue_status(q, &state) && state.finished && !masked);

    /* A full prerender queue only takes a successor at its deadline.
       Exercise both the configured depth and a loan using the third slot. */
    for(unsigned depth = 1; depth <= 3; ++depth) {
        sequence = releases = pulls = 0;
        wake = PICTURE;
        sample_time = 0;
        expected_lead = 4800;
        q = kosdec_sfd_queue_init(memory, bytes, profile, &system, &parts);
        assert(!kosdec_sfd_queue_prerender(q, depth, expected_lead));
        for(unsigned i = 1; i <= depth; ++i) {
            deadline = i * 1000;
            assert(!kosdec_sfd_queue_visit(q, false));
        }
        if(depth == 3)
            assert(!kosdec_sfd_queue_acquire(q, &first));
        deadline += 1000;
        expected_lead = 0;
        assert(!kosdec_sfd_queue_visit(q, false));
        assert(!kosdec_sfd_queue_status(q, &state));
        assert(state.published == depth && !state.superseded && releases == depth);
        sample_time = deadline;
        assert(!kosdec_sfd_queue_visit(q, false));
        assert(!kosdec_sfd_queue_status(q, &state));
        assert(state.published == depth + 1 && state.superseded == 1);
        if(depth == 3) {
            assert(first.frame.y[0] == 1);
            assert(!kosdec_sfd_queue_release(&first));
        }
        for(unsigned serial = depth == 3 ? 3 : 2; serial <= depth + 1; ++serial) {
            assert(!kosdec_sfd_queue_acquire(q, &next) && next.serial == serial);
            assert(!kosdec_sfd_queue_release(&next));
        }
        assert(kosdec_sfd_queue_acquire(q, &next) == EAGAIN);
        if(depth == 1) {
            /* Releasing the loan restores early admission without waiting
               for the next timestamp or reconfiguring the producer. */
            expected_lead = 4800;
            deadline += 1000;
            assert(!kosdec_sfd_queue_visit(q, false));
            assert(!kosdec_sfd_queue_acquire(q, &next) && next.serial == 3);
            assert(!kosdec_sfd_queue_release(&next));
        }
    }
    /* A slow decode spans several device samples. Prepare at most two
       pictures, preserving a renderer loan and every waiting picture. */
    for(unsigned depth = 1; depth <= 3; ++depth) {
        sequence = releases = pulls = 0;
        sample_time = 100;
        expected_lead = 1600;
        deadline = sample_time + expected_lead;
        q = kosdec_sfd_queue_init(memory, bytes, profile, &system, &parts);
        assert(!kosdec_sfd_queue_prerender(q, depth, expected_lead));
        long_decode = true;
        assert(!kosdec_sfd_queue_visit(q, false));
        assert(pulls == (depth == 1 ? 1u : 2u) && releases == pulls);
        assert(!kosdec_sfd_queue_acquire(q, &first) && first.serial == 1);
        assert(!kosdec_sfd_picture_gate(&first, 0, &gate));
        assert(!kosdec_sfd_display_ready(2, &gate));
        if(depth == 3) {
            /* With one loan and one waiting picture only one slot remains. */
            assert(!kosdec_sfd_queue_visit(q, false));
            assert(pulls == 3 && releases == 3 && first.frame.y[0] == 1);
        }
        long_decode = false;
        assert(!kosdec_sfd_queue_status(q, &state));
        assert(state.published == depth && !state.superseded);
        assert(!kosdec_sfd_queue_release(&first));
        for(unsigned serial = 2; serial <= depth; ++serial) {
            assert(!kosdec_sfd_queue_acquire(q, &next) && next.serial == serial);
            assert(!kosdec_sfd_queue_release(&next));
        }
        assert(kosdec_sfd_queue_acquire(q, &next) == EAGAIN);
    }
    /* Compare the complete DMA source against the planar conversion. */
    mock_profile = KOSDEC_SFD_PICTURE_256X256;
    bytes = kosdec_sfd_queue_bytes(mock_profile);
    prerender = false;
    sequence = releases = pulls = expected_lead = 0;
    wake = PICTURE;
    q = kosdec_sfd_queue_init(memory, bytes, mock_profile, &system, &parts);
    assert(!kosdec_sfd_queue_visit(q, true) && !kosdec_sfd_queue_acquire(q, &first));
    assert(!kosdec_sfd_picture_yuv420(&first, blocks, 256, 256, sizeof(blocks)));
    assert(!kosdec_sfd_queue_release(&first));

    sequence = releases = pulls = 0;
    q = kosdec_sfd_queue_init(memory, bytes, mock_profile, &system, &parts);
    assert(!kosdec_sfd_queue_pack_yuv420(q));
    assert(!kosdec_sfd_queue_visit(q, true) && !kosdec_sfd_queue_acquire(q, &first));
    assert(kosdec_sfd_queue_pack_yuv420(q) == EBUSY);
    assert(first.frame.index == 1 && first.frame.profile == mock_profile);
    assert(!first.frame.y && !first.frame.cb && !first.frame.cr && !first.frame.alpha);
    assert(kosdec_sfd_picture_rgb565(&first, pixels, 256, Y) == ENOTSUP);
    assert(kosdec_sfd_picture_yuv420(&first, blocks, 256, 256, sizeof(blocks)) == ENOTSUP);
    assert(kosdec_sfd_picture_yuv420_view(&first, NULL, &length) == EINVAL);
    assert(kosdec_sfd_picture_yuv420_view(&first, &view, NULL) == EINVAL);
    assert(!kosdec_sfd_picture_yuv420_view(&first, &view, &length));
    assert(!((uintptr_t)view % 32) && length == Y * 3 / 2 && !memcmp(view, blocks, length));
    /* The renderer can hold the source through DMA while publications turn over. */
    for(unsigned i = 0; i < 4; ++i)
        assert(!kosdec_sfd_queue_visit(q, false));
    assert(releases == 5 && !memcmp(view, blocks, length));
    stale = first;
    assert(!kosdec_sfd_queue_release(&first) && !kosdec_sfd_queue_acquire(q, &next));
    assert(kosdec_sfd_picture_yuv420_view(&stale, &view, &length) == EINVAL);
    assert(!kosdec_sfd_picture_yuv420_view(&next, &view, &length));
    assert(next.frame.index == 5 && ((const uint8_t *)view)[128] == 5);
    assert(!kosdec_sfd_queue_release(&next));
    free(memory);
    puts("SFD QUEUE PASS packed loans, gated flips, prerender capacity, slot reuse, tail clock, atomic renderer wake, ordered bursts, delayed renderer, alpha, stale release, YUV tiles, RGB565 bounds and drain");
}

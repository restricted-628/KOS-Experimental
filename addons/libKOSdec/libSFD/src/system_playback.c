/* Copyright (C) 2026 Joseph Black */

#include "system_internal.h"
#include "audio_link_internal.h"

#include <kosdec/sfd_playback.h>
#include <kos/timer.h>
#include <errno.h>

static int run(struct kosdec_sfd_system *system, struct kosdec_sfd_playback *playback,
    bool audio_only, struct sfd_playback_hooks *extra) {
    int result = sfd_system_begin(system);
    if(result)
        return result;
    if(extra && extra->visit) {
        extra->last_ms = (uint32_t)timer_ms_gettime64();
        extra->visit(extra->context, false);
    }
    uint32_t counter;
    bool qualified = sfd_system_field(system, &counter);
    result = audio_only ? sfd_playback_audio_due(playback, counter) :
        sfd_playback_service_clocked(playback, qualified, counter, &system->field_counter, extra);
    enum kosdec_sfd_player_state state;
    if(result && system->error && kosdec_sfd_playback_get_status(playback, &state) &&
       state == KOSDEC_SFD_PLAYER_FAILED)
        sfd_system_report(system, KOSDEC_SFD_ERROR_PLAYBACK, 0, result, "Audio/video playback failed");
    system->servicing = false;
    return result;
}

int kosdec_sfd_system_service_playback(struct kosdec_sfd_system *system,
    struct kosdec_sfd_playback *playback) {
    return run(system, playback, false, NULL);
}

int sfd_system_service_queued(struct kosdec_sfd_system *system,
    struct kosdec_sfd_playback *playback, void (*sample)(void *, uint64_t), void *context) {
    struct sfd_playback_hooks hooks = {.sample = sample, .context = context};
    return run(system, playback, false, &hooks);
}

int kosdec_sfd_system_service_interleaved(struct kosdec_sfd_system *system,
    struct kosdec_sfd_playback *playback, kosdec_sfd_audio_visit_fn visit,
    void *context, uint32_t interval_ms) {
    if(!playback || !visit || !interval_ms)
        return EINVAL;
    struct sfd_playback_hooks extra = {.visit = visit, .context = context, .interval_ms = interval_ms};
    return run(system, playback, false, &extra);
}

int kosdec_sfd_system_service_audio(struct kosdec_sfd_system *system,
    struct kosdec_sfd_playback *playback) {
    return run(system, playback, true, NULL);
}

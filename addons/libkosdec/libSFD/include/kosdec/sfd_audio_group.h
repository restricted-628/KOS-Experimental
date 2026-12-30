/* Copyright (C) 2026 Joseph Black */
#ifndef KOSDEC_SFD_AUDIO_GROUP_H
#define KOSDEC_SFD_AUDIO_GROUP_H

#include <kosdec/adx_group.h>
#include <kosdec/sfd_system.h>
#include <errno.h>

#ifdef __cplusplus
extern "C" {
#endif

struct kosdec_sfd_audio_pass {
    struct kosdec_adx_group *group;
    struct kosdec_adx_group_result result;
};

static inline void kosdec_sfd_visit_group(void *context, bool output_only) {
    struct kosdec_sfd_audio_pass *pass = (struct kosdec_sfd_audio_pass *)context;
    struct kosdec_adx_group_result step = {0, 0, 0};
    int rc = output_only ? kosdec_adx_group_service_output(pass->group, &step) :
        kosdec_adx_group_poll(pass->group, pass->group->capacity, &step);
    pass->result.visited |= step.visited;
    pass->result.failed |= step.failed;
    if(rc && !pass->result.first_error)
        pass->result.first_error = step.first_error ? step.first_error : errno;
}

/* One serialized service pass for a movie and independent music/voices.
   Movie audio keeps its own selected stream, FIFO and presentation clock.
   Return the movie/system result. Check out->first_error independently for
   audio failures. A failed voice never prevents the movie or siblings
   from running. No persistent registration or ownership transfer. */
static inline int kosdec_sfd_system_service_group(struct kosdec_sfd_system *system,
    struct kosdec_sfd_playback *movie, struct kosdec_adx_group *group,
    uint32_t interval_ms, struct kosdec_adx_group_result *out) {
    if(!group || !out) return EINVAL;
    struct kosdec_sfd_audio_pass pass = {group, {0, 0, 0}};
    int rc = kosdec_sfd_system_service_interleaved(system, movie,
        kosdec_sfd_visit_group, &pass, interval_ms);
    *out = pass.result;
    return rc;
}

#ifdef __cplusplus
}
#endif
#endif

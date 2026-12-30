/* Copyright (C) 2026 Joseph Black */
#ifndef KOSDEC_SFD_AUTO_H
#define KOSDEC_SFD_AUTO_H
#include <kosdec/adx_auto.h>
#include <kosdec/sfd_playback.h>
#include <kosdec/sfd_system.h>
#include <errno.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Adapter for kosdec_adx_auto_start. The owner runs the full movie pass
   including the selected audio stream. The system hook remains the sole
   time source for movie fields. Timer passes never advance that counter.
   Use auto_call for serialized presenter access. Copy or stage a picture
   before releasing it. Keep scene submission on the renderer thread. */
struct kosdec_sfd_auto {
    struct kosdec_sfd_system *system;
    struct kosdec_sfd_playback *playback;
};

static inline int kosdec_sfd_auto_playback(void *context, bool vblank) {
    struct kosdec_sfd_auto *movie = (struct kosdec_sfd_auto *)context;
    (void)vblank;
    if(!movie || !movie->playback || !movie->system) {
        errno = EINVAL;
        return -1;
    }
    if(kosdec_sfd_playback_finished(movie->playback))
        return 0;
    int error = kosdec_sfd_system_service_playback(movie->system, movie->playback);
    if(!error)
        return 0;
    errno = error;
    return -1;
}

#ifdef __cplusplus
}
#endif
#endif

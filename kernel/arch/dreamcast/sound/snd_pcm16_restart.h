/* KallistiOS ##version##
   Private Dreamcast PCM16 restart for an exclusively owned sound session. */
#ifndef SND_PCM16_RESTART_H
#define SND_PCM16_RESTART_H
#include "snd_ordinary_pcm16.h"
#include <dc/sound/playback.h>

/* AICA_PCM16_RESTART reserves a silent PCM loop at stream init. After
   checked STOP, move the same channels onto that loop before rewriting
   their old rings. A failed attempted operation requires checked STOP.
   Keep every reservation until sound shutdown. */
int snd_ordinary_pcm16_restart(snd_ordinary_pcm16_t *pcm,
    const snd_stream_config_t *config, snd_ordinary_pcm16_fill_t fill,
    void *context, uint32_t timeout_ms, bool *attempted);

/* Supply a freshly observed stopped mono port. Success returns the new
   stopped identity after a silent successor was observed advancing.
   On failure keep the old storage pinned and quarantine the port. */
int snd_pcm16_park_port(const snd_port_playback_state_t *old, uint32_t timeout_ms,
                        snd_port_playback_state_t *parked);
#endif

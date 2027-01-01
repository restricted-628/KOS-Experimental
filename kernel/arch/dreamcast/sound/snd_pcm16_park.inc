#include "snd_pcm16_restart.h"

/* The stream session owns this loop permanently. No old sample range is
   overwritten until the same channel has advanced on a different source.
   Check the live slot as well as the ARM command identity. */
static int park_config(snd_channel_config_t *config, uint32_t session) {
    if(!park_ram || session != park_session || !max_channels) {
        errno = ENODEV;
        return -1;
    }
    snd_channel_config_init(config);
    config->format = SND_CHANNEL_SAMPLE_PCM16;
    config->sample_address = park_ram;
    config->sample_rate = 22050;
    config->sample_count = config->loop_end = PARK_FRAMES;
    config->loop_enabled = true;
    config->envelope.release_rate = 31;
    config->volume = config->routing.direct_level = config->routing.effect_send = 0;
    return snd_channel_config_validate(config);
}

static bool park_matches(unsigned channel, uint32_t position) {
    uintptr_t slot = UINT32_C(0xa0700000) + channel * 0x80u;
    uint32_t control = g2_read_32(slot);
    uint32_t address = ((control & 0x7fu) << 16) | (g2_read_32(slot + 4) & 0xffffu);
    return address == park_ram && (control & 0x4780u) == 0x4200u &&
           !(g2_read_32(slot + 8) & 0xffffu) &&
           (g2_read_32(slot + 12) & 0xffffu) == PARK_FRAMES && position < PARK_FRAMES;
}

static int park_stale(void) {
    errno = ESTALE;
    return -1;
}

static int park_receipt(const snd_port_operation_t *op, uint32_t session, unsigned channel,
                        uint64_t deadline, bool start) {
    snd_channel_observation_t obs;
    uint32_t left = stream_time_remaining(deadline);
    if(!left) { errno = ETIMEDOUT; return -1; }
    if(snd_port_playback_poll(op, left, &obs) < 0)
        return -1;
    left = stream_time_remaining(deadline);
    if(!left) { errno = ETIMEDOUT; return -1; }
    if(snd_port_playback_consume(op, left) < 0)
        return -1;
    if(op->session != session || obs.session != session || obs.channel != channel ||
       obs.token != op->token || obs.result != SND_OBSERVATION_APPLIED ||
       obs.operation != (start ? SND_OBSERVATION_START : SND_OBSERVATION_STOP) ||
       obs.attribution_kind != SND_OBSERVATION_ATTR_MANAGED ||
       obs.attribution_token != op->token || obs.key_on != start)
        return park_stale();
    return 0;
}

int snd_pcm16_park_port(const snd_port_playback_state_t *old, uint32_t timeout_ms,
                        snd_port_playback_state_t *parked) {
    snd_channel_config_t config;
    if(!old || !parked || !timeout_ms || !old->start_token || old->channel >= 64 ||
       old->state != SND_PLAYBACK_STOPPED || old->key_on || irq_inside_int()) {
        errno = EINVAL;
        return -1;
    }
    if(park_config(&config, old->session) < 0)
        return -1;
    uint64_t deadline = timer_ms_gettime64() + timeout_ms;
    snd_port_playback_state_t state;
    if(snd_port_playback_get_state(old->port, timeout_ms, &state) < 0)
        return -1;
    if(state.session != old->session || state.channel != old->channel ||
       state.start_token != old->start_token || state.command_token != old->command_token ||
       state.state != SND_PLAYBACK_STOPPED || state.key_on)
        return park_stale();
    snd_port_operation_t start, stop;
    int admitted = snd_port_playback_start(old->port, &config, 0, &start);
    if(!admitted) errno = EBUSY;
    if(admitted <= 0 || park_receipt(&start, old->session, old->channel, deadline, true) < 0)
        return -1;
    uint32_t previous = UINT32_MAX;
    for(;;) {
        uint32_t left = stream_time_remaining(deadline);
        if(!left) { errno = ETIMEDOUT; return -1; }
        if(snd_port_playback_get_state(old->port, left, &state) < 0)
            return -1;
        if(state.session != old->session || state.channel != old->channel ||
           start.token <= old->command_token || state.start_token != start.token ||
           state.command_token != start.token || state.state != SND_PLAYBACK_ACTIVE ||
           !state.key_on || !park_matches(state.channel, state.position))
            return park_stale();
        if(previous != UINT32_MAX && previous != state.position)
            break;
        previous = state.position;
        thd_pass();
    }
    if(snd_port_playback_stop(old->port, &stop) < 0 ||
       park_receipt(&stop, old->session, old->channel, deadline, false) < 0)
        return -1;
    uint32_t left = stream_time_remaining(deadline);
    if(!left) { errno = ETIMEDOUT; return -1; }
    if(snd_port_playback_get_state(old->port, left, &state) < 0)
        return -1;
    if(state.session != old->session || state.channel != old->channel ||
       state.start_token != start.token || state.command_token != stop.token ||
       stop.token <= start.token || state.state != SND_PLAYBACK_STOPPED || state.key_on)
        return park_stale();
    *parked = state;
    return 0;
}

static int restart_park(snd_ordinary_pcm16_t *pcm, const strchan_t *stream, uint64_t deadline) {
    snd_channel_config_t config;
    if(park_config(&config, pcm->session) < 0)
        return -1;
    for(unsigned i = 0; i < pcm->channels; ++i)
        if(snd_observation_submit_until(stream->ch[i], SND_OBSERVATION_START, &config,
                0, 0, &pcm->voice[i].receipt, deadline) < 0)
            return -1;
    if(ordinary_pcm16_confirm_controls(pcm, SND_OBSERVATION_START, true, deadline) < 0)
        return -1;
    for(unsigned i = 0; i < pcm->channels; ++i) {
        uint32_t previous = UINT32_MAX;
        for(;;) {
            aica_completion_channel_t c;
            uint64_t before, after;
            if(!stream_time_remaining(deadline)) { errno = ETIMEDOUT; return -1; }
            if(snd_observation_completion_until(stream->ch[i], pcm->session,
                                               deadline, &c, &before, &after) < 0)
                return -1;
            if(c.session != pcm->session || c.start_token != pcm->voice[i].start ||
               c.command_token != c.start_token || c.state != AICA_COMPLETION_ACTIVE ||
               c.attribution_kind != AICA_OBSERVATION_ATTR_MANAGED || !c.key_on ||
               !park_matches(stream->ch[i], c.position))
                return park_stale();
            if(previous != UINT32_MAX && previous != c.position)
                break;
            previous = c.position;
            thd_pass();
        }
    }
    for(unsigned i = 0; i < pcm->channels; ++i)
        if(snd_observation_submit_until(stream->ch[i], SND_OBSERVATION_STOP, NULL,
                0, 0, &pcm->voice[i].receipt, deadline) < 0)
            return -1;
    return ordinary_pcm16_confirm_controls(pcm, SND_OBSERVATION_STOP, false, deadline);
}

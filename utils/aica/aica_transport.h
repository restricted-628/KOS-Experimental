/* KallistiOS ##version## */
/* Optional application-side adapters for the private music.mk clients.
   One owner thread serializes all commands and retries. */
#ifndef KOS_AICA_TRANSPORT_H
#define KOS_AICA_TRANSPORT_H
#include <dc/sound/mixer.h>
#include <errno.h>
#include "live-owner.h"

typedef enum {
    AICA_GROUP_VOLUME, AICA_GROUP_PAUSE, AICA_GROUP_RESUME, AICA_GROUP_STOP
} aica_group_action_t;

typedef enum {
    AICA_TARGET_BUS, AICA_TARGET_SEQUENCE, AICA_TARGET_STREAM
} aica_target_kind_t;

typedef struct {
    aica_target_kind_t kind;
    union {
        snd_bus_t *bus;
        struct {
            asql_owner_t *owner;
            uint32_t port, generation, channel;
        } sequence;
        struct {
            snd_stream_hnd_t handle;
            const snd_stream_config_t *config;
            uint32_t timeout_ms;
        } stream;
    };
} aica_target_t;

typedef struct {
    const aica_target_t *targets;
    size_t count, completed;
    uint32_t cookie;
    aica_group_action_t action;
    uint8_t volume;
    int result;
} aica_group_command_t;

static inline int aica_transport_error(int error) {
    errno = error;
    return -1;
}

/* Start with zeroed storage. Keep the immutable targets, original stream
   settings, unrecycled handles, owners and attached resources alive until
   completion. A stream supports level and stop, not transport pause. */
static inline int aica_group_begin(aica_group_command_t *cmd,
                                  const aica_target_t *targets, size_t count,
                                  aica_group_action_t action, uint8_t volume) {
    if(!cmd || !targets || !count || (unsigned)action > AICA_GROUP_STOP)
        return aica_transport_error(EINVAL);
    if(cmd->completed != cmd->count) return aica_transport_error(EBUSY);
    for(size_t i = 0; i < count; ++i) {
        const aica_target_t *t = targets + i;
        switch(t->kind) {
            case AICA_TARGET_BUS:
                if(!t->bus || !t->bus->mixer || t->bus->session != t->bus->mixer->session)
                    return aica_transport_error(ESTALE);
                break;
            case AICA_TARGET_STREAM:
                if(action == AICA_GROUP_PAUSE || action == AICA_GROUP_RESUME)
                    return aica_transport_error(ENOTSUP);
                if(t->stream.handle < 0 || t->stream.handle >= SND_STREAM_MAX ||
                   !t->stream.timeout_ms || !t->stream.config ||
                   t->stream.config->channels < 1 || t->stream.config->channels > 2)
                    return aica_transport_error(EINVAL);
                break;
            case AICA_TARGET_SEQUENCE:
                if(!t->sequence.owner || t->sequence.port >= 8 ||
                   !t->sequence.generation || t->sequence.channel >= 16)
                    return aica_transport_error(EINVAL);
                break;
            default:
                return aica_transport_error(EINVAL);
        }
    }
    *cmd = (aica_group_command_t){.targets=targets, .count=count, .action=action,
                                 .volume=volume};
    return 0;
}

/* Abandon only the unsubmitted suffix after a failure. Never clears a
   pending receipt or reverses earlier commands. Stream ownership is unchanged. */
static inline int aica_group_discard(aica_group_command_t *cmd) {
    if(!cmd) return aica_transport_error(EINVAL);
    if(cmd->cookie) return aica_transport_error(EBUSY);
    *cmd = (aica_group_command_t){0};
    return 0;
}

/* Service one target or one pending receipt. Return 1 complete, 0 more,
   -1 failure. Actions are ordered, not atomic. completed is the applied prefix.
   Keep a pending cookie through timeout. Retry the exact owner request, never
   issue a duplicate. A lost owner retains all physical leases. */
static inline int aica_group_step(aica_group_command_t *cmd) {
    if(!cmd || !cmd->targets) return aica_transport_error(EINVAL);
    if(cmd->completed == cmd->count) return 1;
    const aica_target_t *t = cmd->targets + cmd->completed;
    int rc;
    if(t->kind == AICA_TARGET_BUS) {
        if(cmd->action == AICA_GROUP_VOLUME)
            rc = snd_bus_mix(t->bus, cmd->volume, 128, 0);
        else if(cmd->action == AICA_GROUP_STOP)
            rc = snd_bus_stop(t->bus);
        else
            rc = snd_bus_pause(t->bus, cmd->action == AICA_GROUP_PAUSE);
        if(rc < 0) return -1;
    }
    else if(t->kind == AICA_TARGET_STREAM) {
        if(cmd->action == AICA_GROUP_STOP)
            rc = snd_stream_stop_ex(t->stream.handle, t->stream.timeout_ms);
        else {
            snd_stream_config_t config = *t->stream.config;
            for(unsigned i = 0; i < config.channels; ++i)
                config.channel[i].volume = (config.channel[i].volume * cmd->volume + 127) / 255;
            rc = snd_stream_update(t->stream.handle, &config, SND_CHANNEL_UPDATE_VOLUME);
        }
        if(rc < 0) return -1;
    }
    else {
        static const unsigned ops[] = {ASQL_MIX, ASQL_PAUSE, ASQL_CONTINUE, ASQL_STOP};
        asql_owner_t *owner = t->sequence.owner;
        if(!cmd->cookie) {
            uint32_t args[4] = {0};
            if(cmd->action == AICA_GROUP_VOLUME) {
                args[0] = t->sequence.channel;
                args[1] = AICA_MIX_VOLUME;
                args[2] = (cmd->volume * 127 + 127) / 255;
                args[3] = AICA_MIX_LIVE;
            }
            rc = asql_owner_command(owner, ops[cmd->action], t->sequence.port,
                                    t->sequence.generation, args);
            if(rc < 0) return -1;
            cmd->cookie = owner->client.cookie;
            return 0;
        }
        if(owner->client.cookie != cmd->cookie) return aica_transport_error(ESTALE);
        rc = asql_owner_poll(owner);
        if(rc <= 0) return rc;
        const asql_receipt_t *r = &owner->client.receipt;
        if(r->cookie != cmd->cookie || r->operation != ops[cmd->action] ||
           r->session != owner->session || r->flags & 6u)
            return aica_transport_error(ESTALE);
        cmd->result = r->result;
        if(asql_owner_consume(owner) < 0) return -1;
        cmd->cookie = 0;
        if(cmd->result) return aica_transport_error(cmd->result == ASQL_BUSY ? EBUSY : EIO);
    }
    return ++cmd->completed == cmd->count;
}

/* Drive an armed MIDI cursor on a direct open port with input mode enabled.
   Initialize *cookie to zero. Retain it on timeout and retry the same command
   through the music owner. Returns 1 once all bytes are admitted, 0 pending
   or waiting for tick, -1 on error. Only this service may use the owner. */
static inline int aica_midi_step(aica_music_owner_t *owner, snd_midi_cursor_t *cursor,
                                 uint64_t tick, uint32_t *cookie) {
    if(!owner || !cursor || !cookie || !cursor->blocks)
        return aica_transport_error(EINVAL);
    if(owner->session != cursor->session) return aica_transport_error(ESTALE);
    if(!*cookie) {
        uint32_t args[4];
        int rc = snd_midi_prepare(cursor, tick, args);
        if(rc < 0) return -1;
        if(!rc) return cursor->index == cursor->count;
        if(aica_music_owner_command(owner, AICA_MUSIC_WIRE_OUTPUT, cursor->port,
                                    cursor->generation, args) < 0) return -1;
        *cookie = owner->client.cookie;
        return 0;
    }
    if(owner->client.cookie != *cookie) return aica_transport_error(ESTALE);
    int rc = aica_music_owner_poll(owner);
    if(rc <= 0) return rc;
    const aica_music_receipt_t *r = &owner->client.receipt;
    if(r->cookie != *cookie || r->session != cursor->session ||
       r->operation != AICA_MUSIC_WIRE_OUTPUT || r->flags & 6u ||
       r->request[2] != cursor->port || r->request[3] != cursor->generation)
        return aica_transport_error(ESTALE);
    rc = r->result;
    if(aica_music_owner_consume(owner) < 0) return -1;
    *cookie = 0;
    if(rc == AICA_MUSIC_BUSY) return 0;
    if(rc) return aica_transport_error(EIO);
    if(snd_midi_accepted(cursor, cursor->session, cursor->port, cursor->generation)) return -1;
    return cursor->index == cursor->count;
}
#endif

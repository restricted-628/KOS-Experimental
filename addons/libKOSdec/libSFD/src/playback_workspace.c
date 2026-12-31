/* Copyright (C) 2026 Joseph Black */

#include <kosdec/sfd_playback.h>

#include "audio_workspace_internal.h"
#include "audio_link_internal.h"
#include "demux_internal.h"
#include "title_internal.h"
#include "workspace_internal.h"

#include <stdalign.h>

struct playback_layout {
    struct kosdec_sfd_workspace_requirements work;
    size_t playback, audio, coded, stream, pcm;
    size_t pair, alternate, alternate_coded, alternate_pcm;
};

static bool playback_layout(const struct kosdec_sfd_playback_config *config,
    struct playback_layout *layout) {
    if(!config || !config->title.expose_audio ||
       (unsigned)config->cadence > KOSDEC_SFD_VSYNC_VGA ||
       !sfd_audio_coded_capacity_valid(config->audio_coded_bytes) ||
       !sfd_audio_stream_capacity_valid(config->pcm_frames, config->ring_frames))
        return false;

    struct kosdec_sfd_workspace_requirements *work = &layout->work;
    uint8_t other = config->alternate_audio_id;
    if(other && (!sfd_audio_stream_id(other) ||
       other == (config->title.audio_stream_id ? config->title.audio_stream_id : 0xc0)))
        return false;
    size_t end;
    return kosdec_sfd_title_measure(&config->title, work) &&
           sfd_workspace_take(work, kosdec_sfd_playback_workspace_size(),
               kosdec_sfd_playback_workspace_alignment(), &layout->playback) &&
           sfd_workspace_take(work, kosdec_sfd_audio_workspace_size(),
               kosdec_sfd_audio_workspace_alignment(), &layout->audio) &&
           sfd_workspace_take(work, config->audio_coded_bytes, 1, &layout->coded) &&
           sfd_workspace_take(work, kosdec_sfd_audio_stream_workspace_size(),
               kosdec_sfd_audio_stream_workspace_alignment(), &layout->stream) &&
           sfd_workspace_take(work, config->pcm_frames * 2 * sizeof(int16_t),
               alignof(int16_t), &layout->pcm) &&
           (!other || (sfd_workspace_take(work, sizeof(struct sfd_audio_pair),
               alignof(struct sfd_audio_pair), &layout->pair) &&
               sfd_workspace_take(work, kosdec_sfd_audio_workspace_size(),
                   kosdec_sfd_audio_workspace_alignment(), &layout->alternate) &&
               sfd_workspace_take(work, config->audio_coded_bytes, 1, &layout->alternate_coded) &&
               sfd_workspace_take(work, config->pcm_frames * 2 * sizeof(int16_t),
                   alignof(int16_t), &layout->alternate_pcm))) &&
           sfd_workspace_take(work, 0, work->alignment, &end);
}

bool kosdec_sfd_playback_measure(const struct kosdec_sfd_playback_config *config,
    struct kosdec_sfd_workspace_requirements *requirements) {
    struct playback_layout layout;
    if(!requirements || !playback_layout(config, &layout))
        return false;
    *requirements = layout.work;
    return true;
}

bool kosdec_sfd_playback_workspace_init(const struct kosdec_sfd_title_storage *storage,
    const struct kosdec_sfd_playback_config *config,
    const struct kosdec_sfd_render_backend *backend, struct kosdec_sfd_playback_parts *out) {
    struct playback_layout layout;
    struct kosdec_sfd_playback_parts parts = {0};
    if(!out || !playback_layout(config, &layout) ||
       !sfd_workspace_storage_valid(storage, &layout.work) ||
       !kosdec_sfd_title_init(storage, &config->title, backend, &parts.title))
        return false;

    uint8_t *base = storage->memory;
    parts.audio = kosdec_sfd_audio_init(base + layout.audio, kosdec_sfd_audio_workspace_size(),
        base + layout.coded, config->audio_coded_bytes);
    if(!parts.audio)
        return false;
    parts.stream = kosdec_sfd_audio_stream_init(base + layout.stream,
        kosdec_sfd_audio_stream_workspace_size(), parts.audio, parts.title.present,
        (int16_t *)(base + layout.pcm), config->pcm_frames, config->ring_frames);
    parts.playback = kosdec_sfd_playback_init(base + layout.playback,
        kosdec_sfd_playback_workspace_size(), parts.title.player, parts.audio, parts.stream,
        parts.title.present, config->cadence);
    if(!parts.playback) {
        (void)kosdec_sfd_audio_close(parts.audio);
        return false;
    }

    if(config->alternate_audio_id) {
        struct sfd_audio_pair *pair = (void *)(base + layout.pair);
        *pair = (struct sfd_audio_pair){
            .primary_id = config->title.audio_stream_id ? config->title.audio_stream_id : 0xc0,
            .alternate_id = config->alternate_audio_id,
            .pcm = (void *)(base + layout.alternate_pcm),
            .alternate = kosdec_sfd_audio_init(base + layout.alternate,
                kosdec_sfd_audio_workspace_size(), base + layout.alternate_coded,
                config->audio_coded_bytes)
        };
        if(!pair->alternate) {
            (void)kosdec_sfd_audio_close(parts.audio);
            return false;
        }
        sfd_playback_pair(parts.playback, pair);
    }
    /* Split puts all three pictures in the same arena as the queue,
       even when the decoder state lives in external memory. */
    if(config->title.split_decoder && !backend)
        sfd_player_exchange_target(parts.title.player, parts.title.present);
    *out = parts;
    return true;
}

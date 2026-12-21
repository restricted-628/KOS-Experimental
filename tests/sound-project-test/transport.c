#include <assert.h>
#include <string.h>
#include "../sound-observation-test/stubs/types.h"
#include "aica_transport.h"
#include "timed/midi.h"
#include "timed/modulation.h"

static unsigned calls, bytes, pauses;
static uint8_t sent[8];

int snd_stream_stop_ex(snd_stream_hnd_t handle, uint32_t timeout) {
    assert(handle == 12 && timeout == 100);
    return 0;
}

int asql_owner_command(asql_owner_t *o, unsigned op, unsigned port,
                       uint32_t generation, const uint32_t args[4]) {
    assert(port == 2 && generation == 3);
    if(op == ASQL_MIX) {
        assert(args[0] == 5 && args[1] == AICA_MIX_GROUP_GAIN);
        assert(args[2] == 192 && args[3] == AICA_MIX_LIVE);
    }
    else {
        assert(op == ASQL_PAUSE && !args[0]);
        ++pauses;
    }
    o->client.receipt = (asql_receipt_t){.operation=op, .session=o->session,
                                         .cookie=++o->client.cookie};
    return 0;
}

int asql_owner_poll(asql_owner_t *o) {
    (void)o;
    return calls++ != 0;
}

int asql_owner_consume(asql_owner_t *o) {
    (void)o;
    return 0;
}

int aica_music_owner_command(aica_music_owner_t *o, unsigned op, unsigned port,
                             uint32_t generation, const uint32_t args[4]) {
    assert(op == AICA_MUSIC_WIRE_OUTPUT && port == 1 && generation == 2);
    aica_music_receipt_t *r = &o->client.receipt;
    *r = (aica_music_receipt_t){.session=o->session, .operation=op,
                                .cookie=++o->client.cookie};
    r->request[2] = port;
    r->request[3] = generation;
    if(r->cookie == 1) r->result = AICA_MUSIC_BUSY;
    else {
        assert(args[0] && args[0] <= 3 && bytes + args[0] <= sizeof(sent));
        for(unsigned i = 0; i < args[0]; ++i) sent[bytes++] = args[i + 1];
    }
    return 1;
}

int aica_music_owner_poll(aica_music_owner_t *o) {
    (void)o;
    return 1;
}

int aica_music_owner_consume(aica_music_owner_t *o) {
    (void)o;
    return 0;
}

static void repost(void *user, const snd_event_t *event) {
    assert(event->id == 9 && !snd_event_post(user, event));
}

static int modulate(void *user, uint16_t source, uint16_t transform, int32_t *value) {
    assert(!user && !transform && (source == 1 || source == 129));
    *value = source == 1 ? -16384 : 8192;
    return 0;
}

void transport(void) {
    int32_t cents = 0;
    snd_note_t note = {0, 2, 0, 60, 100};
    assert(!snd_modulation_eval(snd_routes_STEREO, 2, &note, 3, modulate, NULL, &cents));
    assert(cents == -150 * 65536);
    assert(snd_modulation_eval(snd_routes_STEREO, 2, &note, 3, NULL, NULL, &cents) < 0);
    assert(cents == -150 * 65536);
    note.program = 5;
    assert(!snd_modulation_eval(snd_routes_STEREO, 2, &note, 3, modulate, NULL, &cents));
    assert(!cents);
    snd_midi_cursor_t c;
    uint32_t cookie = 0, args[4];
    aica_music_owner_t music = {.session=3};
    assert(!snd_midi_arm(&c, snd_midi_SMPTE, 2, 3, 1, 2));
    assert(!aica_midi_step(&music, &c, 0, &cookie) && cookie);
    assert(!aica_midi_step(&music, &c, 0, &cookie) && !cookie && !c.offset);
    assert(snd_midi_accepted(&c, 3, 1, 4) < 0 && errno == ESTALE);
    for(unsigned i = 0; i < 4; ++i) assert(!aica_midi_step(&music, &c, 0, &cookie));
    assert(c.index == 1 && bytes == 4 && !snd_midi_prepare(&c, 4, args));
    assert(snd_midi_prepare(&c, 3, args) < 0 && errno == ESTALE);
    assert(!aica_midi_step(&music, &c, 5, &cookie));
    assert(aica_midi_step(&music, &c, 5, &cookie) == 1);
    assert(bytes == 6 && !memcmp(sent, "\xf0\x7d\x01\x02\x03\xf7", 6));

    snd_events_t events = {0};
    snd_subscription_t sub = {10, 2, 3, repost, &events};
    unsigned missed;
    assert(!snd_event_post(&events, &(snd_event_t){10,2,2,8,0,0}));
    assert(!snd_event_post(&events, &(snd_event_t){10,2,3,9,0,0}));
    assert(snd_events_route(&events, 8, &sub, 1, &missed) == 2);
    assert(missed == 1 && events.count == 1);

    snd_mixer_t mixer;
    snd_mix_voice_t voice;
    snd_bus_t bus = {0};
    assert(!snd_mixer_init(&mixer, &voice, 1, 22050, 1, NULL));
    assert(!snd_bus_open(&bus, &mixer, NULL));
    asql_owner_t owner = {.session=7};
    snd_stream_config_t cfg = {.channels=2};
    cfg.channel[0].volume = 255;
    cfg.channel[1].volume = 128;
    const aica_target_t targets[] = {
        {.kind=AICA_TARGET_BUS, .bus=&bus},
        {.kind=AICA_TARGET_SEQUENCE, .sequence={&owner,2,3,5}},
        {.kind=AICA_TARGET_STREAM, .stream={12,&cfg,100}}
    };
    aica_group_command_t cmd = {0};
    assert(aica_group_begin(&cmd, targets, 3, AICA_GROUP_PAUSE, 0) < 0);
    assert(!bus.paused && errno == ENOTSUP);
    assert(!aica_group_begin(&cmd, targets, 2, AICA_GROUP_PAUSE, 0));
    assert(!aica_group_step(&cmd) && bus.paused);
    assert(!aica_group_step(&cmd) && cmd.cookie && !aica_group_step(&cmd));
    assert(aica_group_begin(&cmd, targets, 1, AICA_GROUP_STOP, 0) < 0);
    assert(aica_group_discard(&cmd) < 0 && errno == EBUSY);
    assert(aica_group_step(&cmd) == 1 && pauses == 1 && cmd.completed == 2);
    assert(!snd_bus_mix(&bus, 0, 0, 0));
    assert(!aica_group_begin(&cmd, targets, 2, AICA_GROUP_VOLUME, 192));
    assert(!aica_group_step(&cmd) && bus.left.value > 0 && !bus.right.value);
    assert(!aica_group_step(&cmd) && cmd.cookie && aica_group_step(&cmd) == 1);
    assert(!aica_group_begin(&cmd, targets + 2, 1, AICA_GROUP_VOLUME, 128));
    assert(aica_group_step(&cmd) == 1 && cfg.channel[1].volume == 128);
    assert(!aica_group_begin(&cmd, targets + 2, 1, AICA_GROUP_STOP, 0));
    assert(aica_group_step(&cmd) == 1);
    assert(!snd_bus_stop(&bus));
}

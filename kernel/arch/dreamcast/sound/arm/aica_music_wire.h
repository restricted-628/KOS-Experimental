/* Original private protocol; selected by the explicit live adapter, not a stable ABI. */
#ifndef AICA_MUSIC_WIRE_H
#define AICA_MUSIC_WIRE_H
#include "aica_music.h"
#define AICA_MUSIC_WIRE_COMMAND 0x0du
#define AICA_MUSIC_WIRE_VERSION 1u
#define AICA_MUSIC_WIRE_PENDING 1
#define AICA_MUSIC_WIRE_CLAIM 1u
#define AICA_MUSIC_WIRE_OPEN 2u
#define AICA_MUSIC_WIRE_CLOSE 3u
#define AICA_MUSIC_WIRE_MESSAGE 4u
#define AICA_MUSIC_WIRE_MUTE 5u
#define AICA_MUSIC_WIRE_GM 6u
#define AICA_MUSIC_WIRE_RELEASE 7u
#define AICA_MUSIC_WIRE_PARAMETER 8u
#define AICA_MUSIC_WIRE_RESET 9u
#define AICA_MUSIC_WIRE_QUERY 10u
#define AICA_MUSIC_WIRE_QUIESCE 11u
#define AICA_MUSIC_WIRE_RESET_ALL 12u
#define AICA_MUSIC_WIRE_CLOSE_ALL 13u
#define AICA_MUSIC_WIRE_INPUT_MODE 14u
#define AICA_MUSIC_WIRE_MIX 15u
#define AICA_MUSIC_WIRE_INSPECT 16u
#define AICA_MUSIC_WIRE_OUTPUT 17u
#define AICA_MIDI_QUEUE 8u
/* Output args: byte count 1..3 followed by bytes, or one control below. */
#define AICA_MIDI_STATUS 0u
#define AICA_MIDI_THRU 4u
static inline int aica_midi_output_valid(const uint32_t a[4]) {
    if(a[0]==AICA_MIDI_THRU) return a[1]<=1 && !a[2] && !a[3];
    if(a[0]>3) return 0;
    for(unsigned i=1;i<=3;i++) if(a[i]>(i<=a[0]?255u:0u)) return 0;
    return 1;
}
typedef struct {
    uint32_t queued,written,dropped,overflows,thru,reserved[14];
} aica_midi_status_t;
/* Successful INSPECT only. Counters cover the firmware lifetime. */
typedef struct {
    uint32_t mix[6], bank, program, expression, sustain;
    int32_t bend;
    uint32_t voices, active_channels, bound_ports, admitted, queue_peak;
    uint32_t work_ticks, peak_ticks, passes;
} aica_music_snapshot_t;
/* Payload words: session, operation, port, generation, four operation arguments.
   Packet timestamp/misc are zero, size16 words, cmd_id is a nonzero increasing
   cookie. One pending host request globally; retries must be byte-identical. */
typedef struct {
    uint32_t sequence, version, ready, session, cookie, operation;
    int32_t result;
    uint32_t flags, request[8]; /* flags1 claimed,2 quiescing,4 faulted; bits8..15 bank pins */
    uint32_t generation,bank,bank_generation,open,mute,gm,release_mode,mailbox;
    int32_t volume,pan,pitch,direct,effect;
    uint32_t fade_remaining[3],queued,applied,rejected,declined,stolen;
    int32_t last_result;
    uint32_t active,held,sustained,releasing,token,cancelled_cookie,updates_pending;
    union { uint32_t reserved[19]; aica_music_snapshot_t snapshot; aica_midi_status_t midi; };
} aica_music_receipt_t;
_Static_assert(sizeof(aica_music_receipt_t)==256,"private music receipt");
typedef struct {
    /* claim atomically establishes an exclusive physical pool, or returns0
       without acquiring it. Pool release is outside this resident-only slice. */
    int (*claim)(void *,uint32_t low,uint32_t high);
    int (*pin_bank)(void *,uint32_t session,uint32_t bank,uint32_t generation);
    int (*unpin_bank)(void *,uint32_t session,uint32_t bank,uint32_t generation);
    void *context;
} aica_music_wire_ops_t;
typedef struct {
    aica_music_t *music;
    volatile aica_music_receipt_t *receipt;
    aica_music_wire_ops_t ops;
    uint32_t session,cookie,cancelled_cookie,request[8];
    uint8_t claimed,pending,faulted,bank_pins;
    uint32_t protected_ports; /* Bound sequence ports; external mutators excluded. */
    uint32_t work_ticks, peak_ticks, passes;
    uint32_t written,dropped,overflows;
    uint8_t bytes[AICA_MIDI_QUEUE],head,count,thru;
    uint32_t input_generation;
    uint8_t input_port, input_sync, input_status, input_first, input_partial;
} aica_music_wire_t;
/* First initialization only. Memory placement/firmware activation and host
   ownership are integration gates; this core assigns no absolute RAM address. */
int aica_music_wire_init(aica_music_wire_t *,aica_music_t *,
    volatile aica_music_receipt_t *,const aica_music_wire_ops_t *);
/* 1 admitted/replayed,0 malformed/stale/conflicting request. Result is in the
   coherent receipt. MESSAGE acknowledges FIFO admission, not voice execution.
   CLOSE skips earlier MIDI work; QUIESCE also cancels a pending control and
   records its cookie. Other controls wait for earlier MIDI work to drain. */
int aica_music_wire_command(aica_music_wire_t *,const aica_cmd_t *,uint32_t active_session);
/* Call after bounded MIDI service. Completes at most one pending control. */
void aica_music_wire_service(aica_music_wire_t *);
void aica_music_wire_service_input(aica_music_wire_t *, uint32_t (*read_fifo)(void),
                                   void (*write_fifo)(uint8_t));
#endif

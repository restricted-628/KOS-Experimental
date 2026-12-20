#include <kos.h>
#include <dc/sound/sound.h>
#include <errno.h>
#include <stdio.h>
#include "music_live.h"
#include "bank.h"
#ifdef MUSIC_LIVE_DSP
#include "programs.h"
#endif
static abk_bank_t bank_owner;
static abk_sample_t samples[ABK_MAX_SAMPLES];
static abk_zone_t zones[ABK_MAX_ZONES];
static aica_music_owner_t music_owner;
#define REQUIRE(x) do { if(!(x)) { printf("MUSIC LIVE FAIL line=%d errno=%d client=%u result=%ld bank=%d\n",__LINE__,errno,music_owner.client.state,(long)music_owner.client.receipt.result,bank_owner.state);goto hold; } } while(0)
static int await_command(void) {
    uint64_t end=timer_ms_gettime64()+5000;
    while(timer_ms_gettime64()<end) {
        int rc=aica_music_owner_poll(&music_owner);
        if(rc<0) return -1;
        if(rc==1) return music_owner.client.receipt.flags&4u?-1:music_owner.client.receipt.result;
        thd_pass();
    }
    return -1; /* Timeout retains every object and physical reservation. */
}
#ifdef MUSIC_LIVE_DSP
/* A command receipt precedes physical routing changes. Wait for a key
   and the requested send on a channel owned by this music pool. */
static int music_send(uint32_t generation, unsigned level) {
    uint32_t args[4] = {AICA_MUSIC_EFFECT, level, 0, 0};
    if(aica_music_owner_command(&music_owner, AICA_MUSIC_WIRE_PARAMETER,
                                0, generation, args) < 0 ||
       await_command() || aica_music_owner_consume(&music_owner))
        return -1;
    uint64_t end = timer_ms_gettime64() + 1000;
    do {
        for(unsigned i = 0; i < 64; ++i) {
            snd_channel_status_ex_t s;
            if(!(music_owner.masks[i / 32] & (1u << (i % 32))))
                continue;
            if(snd_channel_get_status_ex(i, &s)) {
                if(errno != EAGAIN)
                    return -1;
                continue;
            }
            if(s.playing && s.config.routing.effect_send == level * 15 / 127)
                return 0;
        }
        thd_pass();
    } while(timer_ms_gettime64() < end);
    errno = ETIMEDOUT;
    return -1;
}
#endif

int main(void) {
    uint64_t deadline;uint32_t generation,args[4]={0};
    REQUIRE(snd_init()==0);
    REQUIRE(abk_bank_stage(&bank_owner,0,bank,sizeof(bank),samples,ABK_MAX_SAMPLES,
                           zones,ABK_MAX_ZONES,4096,1000)==0);
    deadline=timer_ms_gettime64()+10000;
    while(bank_owner.state==ABKB_STAGING) {
        int rc=abk_bank_poll(&bank_owner,1000);
        REQUIRE(rc==0 || errno==EAGAIN || errno==EBUSY);
        REQUIRE(timer_ms_gettime64()<deadline);thd_pass();
    }
    REQUIRE(bank_owner.state==ABKB_STAGED && abk_bank_publish(&bank_owner,1000)==0);
    while(bank_owner.state==ABKB_PUBLISHING) {
        int rc=abk_bank_poll(&bank_owner,1000);
        REQUIRE(rc==0 || errno==EAGAIN);
        REQUIRE(timer_ms_gettime64()<deadline);thd_pass();
    }
    REQUIRE(bank_owner.state==ABKB_ACTIVE);
    REQUIRE(aica_music_owner_init(&music_owner,8,1000)==0);
    REQUIRE(await_command()==0 && aica_music_owner_consume(&music_owner)==0);
    REQUIRE(aica_music_owner_open(&music_owner,0,&bank_owner)>=0);
    REQUIRE(await_command()==0 && bank_owner.pending==0);
    generation=music_owner.client.receipt.generation;
    REQUIRE(generation && aica_music_owner_consume(&music_owner)==0);
#ifdef MUSIC_LIVE_LOOPBACK
    /* A standalone loopback cable must return CC10 on MIDI channel 16.
       A write count alone does not establish that any input arrived. */
    REQUIRE(aica_music_owner_set_input_mode(&music_owner, 0, generation, 1) >= 0);
    REQUIRE(!await_command() && !aica_music_owner_consume(&music_owner));
    thd_sleep(20);
    const uint8_t pans[] = {17, 101, 64};
    const uint32_t inspect[4] = {15, 0, 0, 0};
    const uint32_t status[4] = {AICA_MIDI_STATUS, 0, 0, 0};
    for(unsigned n = 0; n < sizeof(pans); ++n) {
        const uint32_t bytes[4] = {3, 0xbf, 10, pans[n]};
        REQUIRE(aica_music_owner_command(&music_owner, AICA_MUSIC_WIRE_OUTPUT,
                                         0, generation, bytes) >= 0);
        REQUIRE(!await_command() && !aica_music_owner_consume(&music_owner));
        deadline = timer_ms_gettime64() + 1000;
        bool received = false;
        do {
            thd_sleep(10);
            REQUIRE(aica_music_owner_command(&music_owner, AICA_MUSIC_WIRE_INSPECT,
                                             0, generation, inspect) >= 0);
            REQUIRE(!await_command());
            received = music_owner.client.receipt.snapshot.mix[AICA_MIX_PAN] == pans[n];
            REQUIRE(!aica_music_owner_consume(&music_owner));
        } while(!received && timer_ms_gettime64() < deadline);
        REQUIRE(aica_music_owner_command(&music_owner, AICA_MUSIC_WIRE_OUTPUT,
                                         0, generation, status) >= 0);
        REQUIRE(!await_command());
        aica_midi_status_t io = music_owner.client.receipt.midi;
        REQUIRE(!aica_music_owner_consume(&music_owner));
        printf("MIDI pan=%u returned=%d written=%lu queued=%lu dropped=%lu overflow=%lu\n",
               pans[n], received, (unsigned long)io.written, (unsigned long)io.queued,
               (unsigned long)io.dropped, (unsigned long)io.overflows);
        if(!received || io.queued || io.dropped || io.overflows || io.thru ||
           io.written != 3 * (n + 1)) {
            REQUIRE(aica_music_owner_set_input_mode(&music_owner, 0, generation, 0) >= 0);
            REQUIRE(!await_command() && !aica_music_owner_consume(&music_owner));
            puts("MIDI LOOPBACK FAIL");
            goto hold;
        }
    }
    REQUIRE(aica_music_owner_set_input_mode(&music_owner, 0, generation, 0) >= 0);
    REQUIRE(!await_command() && !aica_music_owner_consume(&music_owner));
    puts("MIDI LOOPBACK PASS");
#endif
    args[0]=0x90;args[1]=60;args[2]=100;args[3]=10;
    REQUIRE(aica_music_owner_command(&music_owner,AICA_MUSIC_WIRE_MESSAGE,0,generation,args)>=0);
    REQUIRE(await_command()==0 && aica_music_owner_consume(&music_owner)==0);
    deadline=timer_ms_gettime64()+5000;
    for(;;) {
        memset(args,0,sizeof(args));
        REQUIRE(aica_music_owner_command(&music_owner,AICA_MUSIC_WIRE_QUERY,0,generation,args)>=0);
        REQUIRE(await_command()==0);
        unsigned active=music_owner.client.receipt.active;
        REQUIRE(aica_music_owner_consume(&music_owner)==0);
        if(active) break;
        REQUIRE(timer_ms_gettime64()<deadline);thd_pass();
    }
    /* Change the bus for future notes first. A later live edit moves this
       held note too. Leave sends at zero so changing the bus stays dry. */
    for(unsigned scope=AICA_MIX_FUTURE; scope<=AICA_MIX_LIVE; ++scope) {
        uint32_t mix[4]={0,AICA_MIX_BUS,7,scope};
        REQUIRE(aica_music_owner_command(&music_owner,AICA_MUSIC_WIRE_MIX,0,generation,mix)>=0);
        REQUIRE(await_command()==0 && aica_music_owner_consume(&music_owner)==0);
        deadline=timer_ms_gettime64()+1000;
        for(;;) {
            REQUIRE(timer_ms_gettime64()<deadline);
            REQUIRE(aica_music_owner_command(&music_owner,AICA_MUSIC_WIRE_INSPECT,0,generation,args)>=0);
            REQUIRE(await_command()==0 && aica_music_owner_consume(&music_owner)==0);
            const aica_music_receipt_t *r=&music_owner.client.receipt;
            if(r->queued || r->updates_pending) continue;
            REQUIRE(r->snapshot.voices==1 && r->snapshot.mix[AICA_MIX_BUS]==7);
            unsigned i=0;
            for(;i<64;i++) {
                snd_channel_status_ex_t s;
                if(!(music_owner.masks[i/32] & (1u<<(i%32)))) continue;
                if(!snd_channel_get_status_ex(i,&s) && s.playing &&
                   s.config.routing.effect_channel==(scope==AICA_MIX_LIVE?7:0)) break;
            }
            if(i<64) break;
        }
    }
    puts("CHANNEL MIX PASS future and live routing");
#ifdef MUSIC_LIVE_DSP
    snd_dsp_status_t before, after;
    REQUIRE(music_send(generation, 0) == 0);
    REQUIRE(snd_dsp_program_load_preset(&aica_program_0, aica_mix_0, 0, 0, 500) == 0);
    REQUIRE(snd_dsp_wait_resume(500) == 0);
    REQUIRE(snd_dsp_get_status(&before) == 0 && before.loaded);
    REQUIRE(music_send(generation, 64) == 0);
    REQUIRE(snd_dsp_program_clear(500) < 0 && errno == EBUSY);
    REQUIRE(snd_dsp_wait_resume(500) == 0);
    REQUIRE(snd_dsp_program_load(&aica_program_5, 500) < 0 && errno == EBUSY);
    REQUIRE(snd_dsp_wait_resume(500) == 0);
    REQUIRE(music_send(generation, 0) == 0);
    REQUIRE(snd_dsp_program_load(&aica_program_1, 500) < 0 && errno == EBUSY);
    REQUIRE(snd_dsp_wait_resume(500) == 0);
    REQUIRE(snd_dsp_get_status(&after) == 0 && after.generation == before.generation);
    REQUIRE(snd_dsp_program_load_preset(&aica_program_5, aica_mix_5, 5, 5, 500) == 0);
    REQUIRE(snd_dsp_wait_resume(500) == 0);
    REQUIRE(snd_dsp_get_status(&after) == 0 && after.generation != before.generation);
    REQUIRE(snd_dsp_program_clear(500) == 0 && snd_dsp_wait_resume(500) == 0);
    REQUIRE(aica_music_owner_command(&music_owner, AICA_MUSIC_WIRE_QUERY, 0, generation, args) >= 0);
    REQUIRE(await_command() == 0 && music_owner.client.receipt.active);
    REQUIRE(aica_music_owner_consume(&music_owner) == 0);
    puts("MUSIC DSP PASS: dry replacement, send exclusion, memory exclusion and resume");
#endif
    thd_sleep(100);
    REQUIRE(aica_music_owner_quiesce(&music_owner)>=0 && await_command()==0);
    REQUIRE(music_owner.client.receipt.active==0 && music_owner.retained && music_owner.count==8);
    int close_rc=abk_bank_close(&bank_owner,1000);
    REQUIRE(close_rc==0 || errno==EAGAIN || errno==EBUSY);
    unsigned busy_seen=close_rc<0 && errno==EBUSY;
    deadline=timer_ms_gettime64()+1000;
    while(timer_ms_gettime64()<deadline) {
        int rc=abk_bank_poll(&bank_owner,1000);
        REQUIRE(rc==0 || errno==EAGAIN || errno==EBUSY);
        if(rc<0 && errno==EBUSY) busy_seen=1;
        REQUIRE(bank_owner.state!=ABKB_CLOSED && bank_owner.address);thd_sleep(10);
    }
    REQUIRE(busy_seen);
    printf("MUSIC LIVE PASS: MIDI start/query/quiesce; played bank and8channels retained; no natural-end or final-fetch claim\n");
hold:
    /* This fixture intentionally remains alive with its ownership. An external
       test runner may terminate emulation; that is not a shutdown proof. */
    for(;;) thd_sleep(1000);
    return 0;
}

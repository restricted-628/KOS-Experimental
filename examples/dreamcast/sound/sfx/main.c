/* KallistiOS ##version##

   main.c
   Copyright (C) 2023 Andy Barajas

   This example program simply demonstrations how to load and play
   sound effects on their own channels as well as on the same channel.
*/

#include <stdio.h>
#include <string.h>
#include <kos/init.h>
#include <dc/biosfont.h>
#include <dc/video.h>
#include <dc/sound/sound.h>
#include <dc/sound/sfxmgr.h>
#include <dc/maple.h>
#include <dc/maple/controller.h>

#define LEFT 0
#define CENTER 128
#define RIGHT 255

static void draw_instructions(uint8_t volume);


int main(int argc, char **argv) {
    uint8_t volume = 128;
    int volume_changed = 1;

    if(vid_set_mode_checked(DM_640x480, PM_RGB555) < 0)
        return 1;
    // Initialize sound system
    if(snd_init() < 0)
        return 1;

    // Load wav files found in romdisk
    // Beep wav files found in the romdisk where provided by
    // https://gamesounds.xyz/?dir=Sound%20Effects/Beeps
    sfxhnd_t beep1 = snd_sfx_load("/rd/beep-1.wav");
    sfxhnd_t beep2 = snd_sfx_load("/rd/beep-2.wav");
    sfxhnd_t beep3 = snd_sfx_load("/rd/beep-3.wav");
    sfxhnd_t beep4 = snd_sfx_load("/rd/beep-4.wav");

    if(!beep1 || !beep2 || !beep3 || !beep4) {
        perror("snd_sfx_load");
        snd_sfx_unload_all();
        snd_shutdown();
        return 1;
    }

    uint32_t sequence = 0;
    maple_device_t *last = NULL;
    for(;;) {
        cont_snapshot_t pad;
        vid_waitvbl();
        maple_device_t *device = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
        if(!device || cont_get_snapshot(device, &pad) < 0) {
            last = NULL;
            continue;
        }

        /* A sample can span several frames. Consume its edges only once. */
        if(device == last && pad.sequence == sequence)
            continue;
        last = device;
        sequence = pad.sequence;

        // Play sounds on different channels
        if(pad.pressed & CONT_A) {
            snd_sfx_play(beep1, volume, CENTER);
        }
        if(pad.pressed & CONT_B) {
            snd_sfx_play(beep2, volume, RIGHT);
        }
        if(pad.pressed & CONT_X) {
            snd_sfx_play(beep3, volume, LEFT);
        }
        if(pad.pressed & CONT_Y) {
            snd_sfx_play(beep4, volume, CENTER);
        }

        // Play sounds on same channel
        if(pad.pressed & CONT_DPAD_DOWN) {
            snd_sfx_play_chn(0, beep1, volume, CENTER);
        }
        if(pad.pressed & CONT_DPAD_RIGHT) {
            snd_sfx_play_chn(0, beep2, volume, RIGHT);
        }
        if(pad.pressed & CONT_DPAD_LEFT) {
            snd_sfx_play_chn(0, beep3, volume, LEFT);
        }
        if(pad.pressed & CONT_DPAD_UP) {
            snd_sfx_play_chn(0, beep4, volume, CENTER);
        }

        // Adjust Volume
        if(pad.state.ltrig > 0) {
            volume_changed = 1;

            if(volume < 255)
                volume++;
        }
        if(pad.state.rtrig > 0) {
            volume_changed = 1;

            if(volume > 0)
                volume--;
        }

        // Exit Program
        if(pad.pressed & CONT_START)
            break;

        if(volume_changed) {
            volume_changed = 0;
            draw_instructions(volume);
        }
    }

    // Unload all sound effects from sound RAM
    snd_sfx_unload(beep1);
    snd_sfx_unload(beep2);
    snd_sfx_unload(beep3);
    snd_sfx_unload(beep4);
    // OR
    // snd_sfx_unload_all();

    snd_shutdown();

    return 0;
}

static void draw_instructions(uint8_t volume) {
    int x = 20, y = 20+24;
    int color = 1;
    char current_volume_str[32];

    memset(current_volume_str, 0, 32);
    snprintf(current_volume_str, 32, "Current Volume: %3i", volume);

    bfont_draw_str(vram_s + y*640+x, 640, color, "Press A,B,X,Y to play beeps on separate channels");
    y += 48;
    bfont_draw_str(vram_s + y*640+x, 640, color, "Press UP,DOWN,LEFT,RIGHT on D-Pad to play beeps");
    y += 24;
    bfont_draw_str(vram_s + y*640+x, 640, color, "on the same channel");
    y += 48;
    bfont_draw_str(vram_s + y*640+x, 640, color, "Press L-Trigger/R-Trigger to +/- volume");
    y += 24;
    bfont_draw_str(vram_s + y*640+x, 640, color, current_volume_str);
    y += 48;
    bfont_draw_str(vram_s + y*640+x, 640, color, "Press Start to exit program");
}

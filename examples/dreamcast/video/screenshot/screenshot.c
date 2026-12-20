/* KallistiOS ##version##

   screenshot.c
   Copyright (C) 2024 Andy Barajas

*/

/* 
   This program demonstrates how to use the vid_screen_shot() function
   to capture and save a screenshot in the PPM format to your computer
   using the DC Tool. This tool requires the '-c "."' command-line argument
   to operate correctly.

   The program cycles through a color gradient background and allows user
   interaction to capture screenshots or exit the program.

   Usage:
   Ensure the '/pc/' directory path is correctly specified in the vid_screen_shot()
   function call so that the screenshot.ppm file is saved in the appropriate
   directory on your computer.
*/

#include <dc/sh4zam.h>
#include <stdio.h>

#include <dc/video.h>
#include <dc/fmath.h>
#include <dc/maple.h>
#include <dc/biosfont.h>
#include <dc/maple/controller.h>

#include <kos/thread.h>

#define SHOW_BLACK_BG  true

/* Keeps track of the amount of screenshots you have taken */
static int counter = 0;

int main(int argc, char **argv) {
    uint8_t r, g, b;
    uint16_t phase = 0;
    uint32_t last_capture = 0;
    char filename[256];

    
    maple_device_t *cont;
    cont_snapshot_t pad;

    /* Set the video mode */
    if(vid_set_mode_checked(DM_640x480, PM_RGB565) < 0)
        return 1;

    while(1) {
        if((cont = maple_enum_type(0, MAPLE_FUNC_CONTROLLER)) != NULL) {
            if(cont_get_snapshot(cont, &pad) < 0) {
                vid_waitvbl();
                continue;
            }

            if(pad.state.buttons & CONT_START)
                break;

            if((pad.pressed & CONT_A) && pad.sequence != last_capture) {
                last_capture = pad.sequence;
                sprintf(filename, "/pc/screenshot%03d.ppm", counter);
                if(vid_screen_shot(filename) < 0)
                    perror(filename);
                counter = (counter + 1) % 1000;
            }
        }

        /* Wait for VBlank */
        vid_waitvbl();
        
        /* Unsigned phase wraps after a turn. Offset each channel by 1/3. */
        r = (uint8_t)(shz_sincosu16(phase).sin * 127.5f + 127.5f);
        g = (uint8_t)(shz_sincosu16(phase + 21845u).sin * 127.5f + 127.5f);
        b = (uint8_t)(shz_sincosu16(phase + 43690u).sin * 127.5f + 127.5f);
        phase += 104;

        /* Draw Background */
        vid_clear(r, g, b);

        /* Draw Foreground */
        bfont_draw_str_vram_fmt(24, 336, SHOW_BLACK_BG, 
            "Press Start to exit\n\nPress A to take a screen shot");

        vid_flip(-1);
    }

    return 0;
}

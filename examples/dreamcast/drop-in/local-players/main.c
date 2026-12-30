/* Two-player lobby. No network initialization or per-port game state. */
#include <kos.h>
#include <kos/multiplayer.h>

KOS_INIT_FLAGS(INIT_DEFAULT);

static void label(int y, const char *text) {
    bfont_draw_str(vram_s + 640 * y + 48, 640, true, text);
}

int main(void) {
    mp_session_t match;
    bool ready[2] = {false, false};
    bool connected[2] = {false, false};

    if(mp_init(&match, 2) || vid_set_mode_checked(DM_640x480, PM_RGB565))
        return 1;

    vid_clear(0, 0, 0);
    label(64, "START: join    A: ready    B+START: quit");
    label(160, "P1: press START");
    label(224, "P2: press START");

    for(;;) {
        vid_waitvbl();
        mp_poll(&match);
        for(unsigned i = 0; i < match.limit; ++i) {
            const mp_player_t *player = &match.frame.players[i];
            const unsigned quit = CONT_B | CONT_START;
            if(player->connected && (player->pad.buttons & quit) == quit)
                return 0;

            /* Keep the player's slot, but require fresh consent on reconnect. */
            bool changed = connected[i] != player->connected;
            connected[i] = player->connected;
            if(!connected[i])
                ready[i] = false;
            else if(player->pressed & CONT_A) {
                ready[i] = !ready[i];
                changed = true;
            }

            if(changed) {
                char line[40];
                const char *state = !connected[i] ? "reconnect" :
                                    ready[i] ? "ready" : "press A";
                snprintf(line, sizeof(line), "P%u (port %c): %-12s",
                         i + 1, 'A' + player->port, state);
                label(160 + 64 * i, line);
            }
        }
    }
}

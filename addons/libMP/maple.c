/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black */
#include <kos/multiplayer.h>
#include <dc/maple.h>
#include <dc/maple/controller.h>
#include <arch/irq.h>

_Static_assert(MAPLE_PORT_COUNT == MP_PLAYERS && CONT_START == (1u << 3),
               "Check multiplayer port and button mapping");

void mp_poll(mp_session_t *s) {
    mp_begin(s);
    for(unsigned port = 0; port < MAPLE_PORT_COUNT; ++port) {
        cont_snapshot_t snap;
        /* Keep the borrowed device alive only through the snapshot copy. */
        irq_mask_t mask = irq_disable();
        maple_device_t *dev = maple_enum_dev(port, 0);
        bool ready = dev && (dev->info.functions & MAPLE_FUNC_CONTROLLER) &&
                     cont_get_snapshot(dev, &snap) == 0;
        irq_restore(mask);
        if(!ready) {
            mp_port_input(s, port, NULL);
            continue;
        }
        const cont_state_t *p = &snap.state;
        mp_pad_t pad = { p->buttons, p->joyx, p->joyy, p->joy2x, p->joy2y,
                         p->ltrig, p->rtrig };
        mp_port_input(s, port, &pad);
    }
}

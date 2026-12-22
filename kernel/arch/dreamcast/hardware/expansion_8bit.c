/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black
*/
#include <errno.h>
#include <dc/asic.h>
#include <dc/g2bus.h>
#include <kos/irq.h>
#include "expansion_8bit.h"

static bool claimed;

int expansion_8bit_claim(void) {
    asic_evt_status_t status;

    if(irq_inside_int()) {
        errno = EPERM;
        return -1;
    }

    irq_disable_scoped();
    if(asic_evt_get_status(ASIC_EVT_EXP_8BIT, &status) < 0)
        return -1;
    if(claimed || status.handler_present) {
        errno = EBUSY;
        return -1;
    }
    claimed = true;
    return 0;
}

void expansion_8bit_release(void) {
    irq_disable_scoped();
    claimed = false;
}

void expansion_8bit_set_modem(bool present) {
    /* SB_G2MDMTO only accepts 0 and 0xff. Leave unknown devices alone. */
    g2_lock_scoped();
    *(volatile uint32_t *)0xa05f7898 = present ? 0xff : 0;
}

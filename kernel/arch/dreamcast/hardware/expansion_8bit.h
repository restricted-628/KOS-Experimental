/* KallistiOS ##version##
   Shared LAN / modem reset and setup exclusion.
   Copyright (C) 2026 Joseph Black
*/
#ifndef KOS_EXPANSION_8BIT_H
#define KOS_EXPANSION_8BIT_H

#include <stdbool.h>

/* Claim before probing or configuring. Hold through all sleeps until the
   device has an IRQ owner or has been returned to an inactive state. */
int expansion_8bit_claim(void);
void expansion_8bit_release(void);
void expansion_8bit_set_modem(bool present);

#endif

/* KallistiOS ##version##

   dcload_syscalls.c

   Copyright (C) 2026 Andy Barajas

*/

#include <dc/dcload.h>

#include <dc/fifo.h>
#include <dc/memory.h>

#include <kos/irq.h>
#include <errno.h>
#ifndef __NAOMI__
#include "gaps_internal.h"

/* dcload-IP 2.0.3 go.s and dcload-crt0.s. Check the launch ABI, not just
   the common dcload magic. Never follow an arbitrary saved stack pointer. */
bool dcload_ip_restart_valid(void) {
    extern uint32_t _arch_old_stack, _arch_old_vbr;
    const volatile uint32_t *entry = (const volatile uint32_t *)0x8c004000;

    return _arch_old_stack == 0x8c00f3fc && _arch_old_vbr == 0x8c00f400
        && *(const volatile uint32_t *)_arch_old_stack == 0xac004000
        && entry[0] == 0x0009a00e /* bra 0x8c004020, nop */
        && entry[1] == 0xdeadbeef && entry[2] == 0x8c0040ae;
}
#endif

/* This is the address where the function pointer for the dcload syscall is fetched from */
#define VEC_DCLOAD        (MEM_AREA_P1_BASE | 0x0C004008)

/*
    This is the single syscall dcload provides. It is then multiplexed out based on the `cmd`
    parameter.
*/

int dcload_syscall_native(dcload_cmd_t cmd, void *param1, void *param2, void *param3) {
    /* Disable IRQs until the syscall returns */
    irq_disable_scoped();

    /* A resident IP loader bypasses KOS's BBA driver and SRAM leases. Once a
       KOS owner takes over, never re-enter its network I/O behind that owner's
       back (including after socket-backend shutdown restores this transport).
       These two metadata calls are retained for KOS's normal startup handoff. */
#ifndef __NAOMI__
    if(cmd != DCLOAD_ASSIGNWRKMEM && cmd != DCLOAD_GETHOSTINFO
            && !gaps_native_loader_allowed()) {
        errno = EBUSY;
        return -1;
    }
#endif

    uintptr_t *syscall_ptr = (uintptr_t *)VEC_DCLOAD;
    int (*syscall)(uintptr_t, uintptr_t, uintptr_t, uintptr_t) =
        (int (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t))(*syscall_ptr);

    /* Ensure that the FIFO buffer is clear */
    /* XXX - Is this needed? It seems like something only for serial. */
    while(FIFO_STATUS & FIFO_SH4)            ;

    /* Make the call */
    return syscall((uintptr_t)cmd, (uintptr_t)param1,
                   (uintptr_t)param2, (uintptr_t)param3);
}

/* KallistiOS ##version##
   Network startup from init.c and hardware.c
   Copyright (C) 2000-2001 Megan Potter
   Copyright (C) 2003 Megan Potter
   Copyright (C) 2013, 2015 Lawrence Sebald
   Copyright (C) 2026 Joseph Black
*/

/* Keep strong NIC and netcore references out of always-linked platform
   objects. Manual networking still brings its own checked retirement. */
#include <errno.h>
#include <kos/init.h>
#include <kos/net.h>
#include <kos/dbgio.h>
#include <kos/dbglog.h>
#include <dc/dcload.h>
#include <dc/fs_dcload.h>
#include <dc/net/broadband_adapter.h>
#include <dc/net/lan_adapter.h>
#include <dc/net/w5500_adapter.h>
#include "../../../net/net_shutdown_internal.h"

void arch_init_net_dcload_ip(void) {
    union {
        uint32_t ipl;
        uint8_t ipb[4];
    } ip = { 0 };

    if(dcload_type == DCLOAD_TYPE_IP) {
        uint32_t tool_ip, tool_port;

        /* Grab the IP address from dcload before we disable dbgio... */
        ip.ipl = dcload_gethostinfo(&tool_ip, &tool_port);
        dbglog(DBG_INFO, "dc-load says our IP is %d.%d.%d.%d\n", ip.ipb[3],
               ip.ipb[2], ip.ipb[1], ip.ipb[0]);
        dbgio_disable();
    }

    net_init(ip.ipl);     /* Enable networking (and drivers) */

    if(dcload_type == DCLOAD_TYPE_IP) {
        if(!dcload_syscall_net_init()) {
            dbgio_enable();
            dbglog(DBG_INFO, "dcload_syscalls_net backend enabled\n");
        }
    }
}

void arch_init_net_no_dcload(void) {
    net_init(0);
}

KOS_INIT_FLAG_WEAK(arch_init_net_dcload_ip, true);
KOS_INIT_FLAG_WEAK(arch_init_net_no_dcload, false);

void arch_init_net(void) {
    KOS_INIT_FLAG_CALL(arch_init_net_dcload_ip);
    KOS_INIT_FLAG_CALL(arch_init_net_no_dcload);
}

void eth_init(void) {
    /* Setup network (this won't do anything unless we enable netcore) */
    bba_init();
    la_init();
    w5500_adapter_init(NULL, true);
}

void eth_shutdown(void) {
    if(arch_net_shutdown_preflight() < 0)
        arch_net_shutdown_wait(errno, NET_SHUTDOWN_ETHERNET);
    la_shutdown();
    if(bba_shutdown() < 0)
        arch_net_shutdown_wait(errno, NET_SHUTDOWN_ETHERNET);
    w5500_adapter_shutdown();
}

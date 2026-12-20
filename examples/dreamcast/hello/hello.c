/* KallistiOS ##version##

   hello.c
   Copyright (C) 2001 Megan Potter
   Copyright (C) 2024 Falco Girgis
*/

#include <kos.h>
#include <stdio.h>

/* Omitting this declaration also selects INIT_DEFAULT. Change the mask here
   to see which services you asked startup to initialize. */
KOS_INIT_FLAGS(INIT_DEFAULT);

int main(void) {
    const uint32_t flags = __kos_init_flags;

    puts("Hello world!");
    printf("KOS Experimental startup request 0x%08lx\n", (unsigned long)flags);
    printf("MMU %s, CD-ROM %s, Maple %s\n",
           flags & INIT_MMU ? "on" : "off",
           flags & INIT_CDROM ? "on" : "off",
           flags & INIT_MAPLE_ALL ? "on" : "off");
    return 0;
}

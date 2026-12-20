/*
 * input.c
 *
 * (C) 2000 Jordan DeLong
 */

#include <errno.h>
#include "kosh.h"
#include "builtin.h"

/* Standalone input adapter. Caller contexts never enter this blocking loop. */
void input_oneloop(void) {
    char buff[256];
    conio_putstr("$ ");
    if(conio_input_getline(-1, buff, sizeof(buff)) < 0) {
        kosh_exit = 1;
        return;
    }
    if(kosh_builtin_line(buff) < 0) {
        if(errno == ENOENT) conio_putstr("Unknown command\n");
        else conio_printf("Command error: errno=%d\n", errno);
    }
}

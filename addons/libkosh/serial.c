/* KallistiOS: opt-in nonblocking SCIF transport for the game console. */
#include "console.h"
#include <dc/scif.h>
#include <errno.h>

int kosh_serial_poll(kosh_console_t *c) {
    kosh_serial_t *b = c ? kosh_serial_attached(c) : NULL;
    if(!b) {
        errno = ENOTCONN;
        return -1;
    }
    for(int i=0; i<32 && b->used; ++i) {
        if(scif_try_write(b->tx[b->head]) < 0) {
            if(errno == EAGAIN) break;
            return -1;
        }
        b->head = (b->head+1)%sizeof(b->tx);
        --b->used;
    }
    if(b->duplex && !b->sampled) {
        scif_status_t status;
        if(scif_get_status(&status)) return -1;
        b->sequence = status.event_sequence;
        b->sampled = true;
    }
    int commands = 0;
    for(int i=0; i<32 && kosh_serial_attached(c) == b && b->duplex; ++i) {
        uint8_t byte;
        int n = scif_read_buffer_nonblock(&byte,1);
        if(n < 0) return -1;
        if(!n) break;
        /* Never execute a potentially truncated command after a reported
           transport error. Require the owner to resynchronize explicitly. */
        if(byte == '\r' || byte == '\n') {
            scif_status_t status;
            if(scif_get_status(&status) || status.event_sequence != b->sequence) {
                b->duplex = false;
                errno = EIO;
                return -1;
            }
        }
        /* A command may detach the bridge. Never consume the next command
           until the transport and its input policy have been checked. */
        int rc = kosh_console_feed(c,&b->input,(const char *)&byte,1);
        if(rc < 0) return -1;
        commands += rc;
    }
    return commands;
}

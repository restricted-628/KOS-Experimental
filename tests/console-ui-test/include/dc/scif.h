/* Host-only stub for the optional nonblocking transport. */
#include <stdint.h>
#include <stddef.h>
int scif_try_write(int byte);
int scif_read_buffer_nonblock(uint8_t *buf, size_t size);
typedef struct { uint32_t event_sequence; } scif_status_t;
int scif_get_status(scif_status_t *status);

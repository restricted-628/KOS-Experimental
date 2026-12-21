#include <kos/fs.h>
#include <stdint.h>
typedef struct cdrom_request cdrom_request_t;
enum { CDROM_REQUEST_QUEUED, CDROM_REQUEST_RUNNING, CDROM_REQUEST_COMPLETE };
typedef struct {
    int state, result, error;
    size_t completed_bytes, data_bytes, io_completed_bytes;
} cdrom_request_status_t;
cdrom_request_t *fs_iso9660_read_direct_async(file_t, void *, size_t, uint32_t,
                                              void *, void *);
int cdrom_request_get_status(cdrom_request_t *, cdrom_request_status_t *);
int cdrom_request_destroy(cdrom_request_t *);
int cdrom_request_cancel(cdrom_request_t *);

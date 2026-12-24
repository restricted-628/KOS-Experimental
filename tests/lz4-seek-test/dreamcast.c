/* KallistiOS ##version##
   Disc probe. Put sample.bin and its KLZS encoding sample.kls on /cd. */
#include <kos.h>
#include <kos/lz4_seek_iso.h>
#include <errno.h>
#include <stdalign.h>
#include <stdio.h>
#include <string.h>

static alignas(32) uint8_t stack[8192], plain[256 * 1024], out[sizeof(plain)];

static int run(lz4_seek_iso_t *s, size_t off, size_t n, bool cancel) {
    if(lz4_seek_iso_start(s, off, out, n))
        return -1;
    if(cancel)
        lz4_seek_iso_cancel(s);
    int rc;
    while(!(rc = lz4_seek_iso_poll(s)))
        thd_pass();
    if(cancel)
        return rc < 0 && errno == ECANCELED ? 0 : -1;
    return rc == 1 && !memcmp(out, plain + off, n) ? 0 : -1;
}

int main(void) {
    puts("KLZS starting");
    file_t raw = fs_open("/cd/sample.bin", O_RDONLY);
    if(raw == FILEHND_INVALID)
        return 1;
    ssize_t n = fs_total(raw);
    if(n < 4 || (size_t)n > sizeof(plain) || fs_read(raw, plain, n) != n)
        return 1;
    fs_close(raw);
    file_t fd = fs_open("/cd/sample.kls", O_RDONLY);
    if(fd == FILEHND_INVALID)
        return 1;

    fiber_service_executor_t *executor = fiber_service_executor_create();
    if(!executor)
        return 1;
    lz4_block_service_t *decoder = lz4_block_service_add(executor, stack,
        sizeof(stack), LZ4_BLOCK_DECODE, 1, 65536, 0);
    int failed = 1;
    if(decoder && !fiber_service_executor_start(executor, NULL)) {
        lz4_seek_iso_t *s = lz4_seek_iso_open_packed(fd, 0, fs_total(fd), decoder, 1000);
        if(s && lz4_seek_iso_size(s) == (uint32_t)n &&
           !run(s, 0, n, true) && !run(s, 1, n - 3, false) &&
           !run(s, n - 1, 1, false) && !run(s, 0, n, false))
            failed = 0;
        if(failed)
            printf("KLZS read error %d\n", errno);
        if(lz4_seek_iso_close(s))
            return 1;
    }
    fs_close(fd);
    if(fiber_service_executor_destroy(executor) ||
       (decoder && lz4_block_service_destroy(decoder)))
        return 1;
    printf("KLZS %s (%ld bytes)\n", failed ? "FAIL" : "PASS", (long)n);
    return failed;
}

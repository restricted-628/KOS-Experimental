/* Serialized fake drive. Deliberately delay destruction after terminal status. */
#include "test_os.h"
#include <kos/ovl_bank.h>
#include <kos/asset_checks.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static unsigned char file[4096];
static unsigned char *vram, *mapping;
static size_t page, protected_bytes;
static bool protect, full_span;
static cdrom_request_t req;
static size_t cursor, reads, stride, reserved;
static int opens, releases, publishes, fail_release, delayed, fault;
static bool running, owned;
static struct thread thread;
struct thread *thd_current = &thread;
int irq_inside_int(void) { return 0; }
uint64_t timer_us_gettime64(void) { return 1; }
void thd_pass(void) {}
int fs_iso9660_get_backend(void) { return FS_ISO9660_BACKEND_DIRECT; }
file_t fs_open(const char *path, int flags) { (void)path; (void)flags; return ++opens; }
int fs_close(file_t fd) { assert(fd && opens); --opens; return 0; }
ssize_t fs_total(file_t fd) { assert(fd); return sizeof(file); }
off_t fs_seek(file_t fd, off_t offset, int whence) {
    assert(fd && whence == SEEK_SET);
    cursor = offset;
    return offset;
}
cdrom_request_t *fs_iso9660_read_direct_async(file_t fd, void *data, size_t n,
                                              unsigned timeout, void *cb, void *arg) {
    assert(!req.data && fd && n && !cb && !arg && timeout == 17);
    assert(!((uintptr_t)data & 31) && cursor + n * 2048 <= sizeof(file));
    ++reads;
    req.data = data;
    req.bytes = n * 2048;
    return &req;
}
int cdrom_request_cancel(cdrom_request_t *r) { assert(r == &req && r->data); return 0; }
int cdrom_request_get_status(cdrom_request_t *r, cdrom_request_status_t *s) {
    assert(r == &req && r->data);
    memcpy(r->data, file + cursor, r->bytes);
    if(protect && r->data == vram) {
        /* Revoke CPU access as soon as the simulated drive finishes.
           The split case leaves the tail on a separate writable page. */
        assert(!protected_bytes && r->bytes == (full_span ? 4096 : 2048));
        protected_bytes = r->bytes == 4096 ? 2 * page : page;
        assert(!mprotect(mapping, protected_bytes, PROT_NONE));
    }
    *s = (cdrom_request_status_t){
        .state = running ? CDROM_REQUEST_RUNNING : CDROM_REQUEST_COMPLETE,
        .completed_bytes = r->bytes, .data_bytes = r->bytes,
        .io_completed_bytes = r->bytes - (fault == 1), .error = fault == 2 ? ETIMEDOUT : 0
    };
    return 0;
}
int cdrom_request_wait(cdrom_request_t *r, uint32_t ms, cdrom_request_status_t *s) {
    assert(r == &req && r->data && !running && !ms && !s);
    return 0;
}
int cdrom_request_destroy(cdrom_request_t *r) {
    assert(!running && r == &req && r->data);
    if(delayed) { delayed = 0; errno = EBUSY; return -1; }
    req.data = NULL;
    return 0;
}
static int reserve(void *ctx, const ovl_bank_catalog_t *c, const ovl_bank_asset_t *a,
                   void **cookie, void **dst, size_t *capacity) {
    assert(!ctx && a == c->assets && !owned);
    *cookie = *dst = vram;
    *capacity = a->bytes;
    if(protect && full_span) *capacity = sizeof(file);
    owned = true;
    return 0;
}
static int copy(void *ctx, void *key, size_t offset, const void *src, size_t n) {
    assert(!ctx && key == vram && !req.data && offset == 2048 && n == 2);
    memcpy(vram + offset, src, n);
    return 0;
}
static int publish(void *ctx, void *key) {
    assert(!ctx && owned && key == vram && !req.data && protected_bytes);
    ++publishes;
    return 0;
}
static int release(void *ctx, void *key) {
    assert(!ctx && owned && key == vram && !req.data);
    if(fail_release) { fail_release = 0; errno = EBUSY; return -1; }
    ++releases;
    owned = false;
    return 0;
}

static int reserve_pair(void *ctx, const ovl_bank_catalog_t *c, const ovl_bank_asset_t *a,
                        void **cookie, void **dst, size_t *capacity) {
    assert(!ctx && c->count == 2 && a == &c->assets[reserved]);
    *cookie = *dst = mapping + stride * reserved++;
    *capacity = 2048;
    return 0;
}
static int publish_pair(void *ctx, void *key) {
    assert(!ctx && !req.data && reserved == 2 && key == mapping + stride * publishes);
    ++publishes;
    return 0;
}
static int release_pair(void *ctx, void *key) {
    assert(!ctx && !req.data && reserved && (key == mapping || key == mapping + stride));
    --reserved;
    return 0;
}
static bool cancel_read(void *data) {
    (void)data;
    return true;
}

int main(void) {
    ovl_bank_options_t opts = {.ram_limit = 16384, .timeout_ms = 17,
        .textures = {NULL, reserve, copy, publish, release}};
    ovl_bank_asset_t row = {.id = 7, .layout = 1, .kind = OVL_BANK_DATA, .span = 4096,
        .bytes = 2050, .encoded = 2050, .alignment = 32};
    memset(file, 0x5a, 2050);
    long pagesize = sysconf(_SC_PAGESIZE);
    assert(pagesize >= 4096);
    page = (size_t)pagesize;
    mapping = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANON, -1, 0);
    assert(mapping != MAP_FAILED);
    vram = mapping + page - 2048;
    memset(vram, 0xcc, sizeof(file));
    ovl_bank_catalog_t catalog = {&row, 1, 4096};
    ovl_bank_t *a = NULL, *b = NULL;
    ovl_bank_group_t group = {0};
    ovl_bank_token_t held = {0};
    ovl_bank_view_t view;
    thread.flags = THD_SERVICE_EXECUTOR;
    assert(ovl_bank_prepare(&a, "/cd/a", &catalog, &opts) < 0 && errno == EDEADLK);
    thread.flags = 0;
    assert(!ovl_bank_prepare(&a, "/cd/a", &catalog, &opts));
    assert(!ovl_bank_activate(&group, a) && !ovl_bank_acquire(&group, &held));
    ovl_bank_asset_t texture = row;
    texture.kind = OVL_BANK_TEXTURE;
    ovl_bank_catalog_t next = {&texture, 1, 4096};
    texture.offset = 2048;
    assert(ovl_bank_prepare_async(&b, "/cd/b", &next, &opts) < 0 && errno == EINVAL);
    texture.offset = 0;
    texture.compressed = true;
    assert(ovl_bank_prepare_async(&b, "/cd/b", &next, &opts) < 0 && errno == ENOTSUP);
    texture.compressed = false;
    opts.textures.copy = NULL;
    assert(ovl_bank_prepare_async(&b, "/cd/b", &next, &opts) < 0 && errno == EINVAL);
    assert(!b && !opens && !owned);
    opts.textures.copy = copy;
    opts.ram_limit = 2048;
    assert(ovl_bank_prepare_async(&b, "/cd/b", &next, &opts) < 0 && errno == ENOSPC);
    assert(!b && !owned && !opens && releases == 1);
    opts.ram_limit = 16384;
    assert(!ovl_bank_prepare_async(&b, "/cd/b", &next, &opts));
    assert(!ovl_bank_poll(b) && !ovl_bank_cancel(b));
    running = true;
    assert(ovl_bank_retire(&b) < 0 && errno == EAGAIN && owned && opens);
    running = false;
    delayed = 1;
    assert(ovl_bank_retire(&b) < 0 && errno == EAGAIN && owned && opens);
    fail_release = 1;
    assert(ovl_bank_retire(&b) < 0 && errno == EBUSY && owned && !opens);
    assert(!ovl_bank_retire(&b) && !b && !owned);
    for(fault = 1; fault <= 2; ++fault) {
        assert(ovl_bank_prepare(&b, "/cd/b", &next, &opts) < 0);
        assert(errno == (fault == 1 ? EIO : ETIMEDOUT));
        assert(ovl_bank_activate(&group, b) < 0 && group.active == a);
        assert(!ovl_bank_retire(&b) && !publishes && !owned && !opens);
    }
    fault = 0;
    protect = true;
    file[4095] = 1; /* Unused sector padding. */
    assert(!ovl_bank_prepare_async(&b, "/cd/b", &next, &opts));
    assert(!ovl_bank_poll(b)); /* Submit the direct prefix. */
    assert(!ovl_bank_poll(b)); /* Reap and submit the tail. */
    assert(ovl_bank_poll(b) == 1 && publishes == 1);
    assert(!ovl_bank_activate(&group, b));
    assert(ovl_bank_retire(&a) < 0 && errno == EBUSY);
    assert(!ovl_bank_get(&held, 7, &view) && !memcmp(view.data, file, 2050));
    ++held.generation;
    assert(ovl_bank_get(&held, 7, &view) < 0 && errno == EINVAL);
    --held.generation;
    assert(!ovl_bank_release(&held) && !ovl_bank_retire(&a));
    assert(!ovl_bank_deactivate(&group) && !ovl_bank_retire(&b));
    assert(!opens && !owned && !req.data && releases == 5);
    assert(protected_bytes == page && !mprotect(mapping, page, PROT_READ | PROT_WRITE));
    assert(!memcmp(vram, file, 2050));
    for(unsigned i = 2050; i < sizeof(file); ++i) assert(vram[i] == 0xcc);

    /* Also cover an allocation large enough for all sector padding. */
    full_span = true;
    protected_bytes = 0;
    assert(!ovl_bank_prepare_async(&b, "/cd/b", &next, &opts));
    assert(!ovl_bank_read_ahead(b, NULL, NULL) && publishes == 1);
    assert(ovl_bank_poll(b) == 1);
    ovl_bank_stats_t stats;
    assert(!ovl_bank_get_stats(b, &stats) && stats.direct_bytes == 2050 &&
           !stats.scratch_bytes && !stats.staged_bytes && stats.sectors == 2);
    assert(publishes == 2 && !ovl_bank_retire(&b) && !opens && !owned);
    assert(protected_bytes == 2 * page && !mprotect(mapping, 2 * page, PROT_READ));
    assert(!memcmp(vram, file, sizeof(file)));
    assert(!mprotect(mapping, 2 * page, PROT_READ | PROT_WRITE));
    protect = false;
    opts.textures = (ovl_bank_target_t){NULL, reserve_pair, copy, publish_pair, release_pair};
    ovl_bank_asset_t pair[2] = {texture, texture};
    for(unsigned i = 0; i < 2; ++i) {
        pair[i].id += i;
        pair[i].offset = 2048 * i;
        pair[i].span = pair[i].encoded = pair[i].bytes = 2048;
    }
    next = (ovl_bank_catalog_t){pair, 2, sizeof(file)};
    for(stride = 2048; stride <= 2080; stride += 32) {
        reads = publishes = 0;
        memset(mapping, 0xcc, 2 * page);
        assert(!ovl_bank_prepare_async(&b, "/cd/b", &next, &opts));
        assert(!ovl_bank_read_ahead(b, NULL, NULL) && !publishes);
        assert(reads == (stride == 2048 ? 1 : 2));
        assert(ovl_bank_poll(b) == 1 && publishes == 2);
        assert(!memcmp(mapping, file, 2048) && !memcmp(mapping + stride, file + 2048, 2048));
        if(stride != 2048) assert(mapping[2048] == 0xcc);
        assert(!ovl_bank_retire(&b) && !reserved);
    }
    reads = publishes = 0;
    assert(!ovl_bank_prepare_async(&b, "/cd/b", &next, &opts));
    assert(ovl_bank_read_ahead(b, cancel_read, NULL) < 0 && errno == ECANCELED);
    assert(!reads && !publishes && !ovl_bank_retire(&b) && !reserved && !opens);
    assert(!munmap(mapping, 2 * page));
    puts("PASS bank preflight, split and full DMA without readback, guards, short read, timeout and drain");
}

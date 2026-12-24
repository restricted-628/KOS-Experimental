/* Serialized fake drive. Deliberately delay destruction after terminal status. */
#include "test_os.h"
#include <kos/ovl_bank.h>
#include <kos/asset_checks.h>
#include "sha256.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static unsigned char file[4096];
static _Alignas(32) unsigned char vram[2080];
static cdrom_request_t req;
static size_t cursor;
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
    req.data = data;
    req.bytes = n * 2048;
    return &req;
}
int cdrom_request_cancel(cdrom_request_t *r) { assert(r == &req && r->data); return 0; }
int cdrom_request_get_status(cdrom_request_t *r, cdrom_request_status_t *s) {
    assert(r == &req && r->data);
    memcpy(r->data, file + cursor, r->bytes);
    *s = (cdrom_request_status_t){
        .state = running ? CDROM_REQUEST_RUNNING : CDROM_REQUEST_COMPLETE,
        .completed_bytes = r->bytes, .data_bytes = r->bytes,
        .io_completed_bytes = r->bytes - (fault == 1), .error = fault == 2 ? ETIMEDOUT : 0
    };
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
    owned = true;
    return 0;
}
static int copy(void *ctx, void *key, size_t offset, const void *src, size_t n) {
    assert(!ctx && key == vram && !req.data && offset == 2048 && n == 2);
    memcpy(vram + offset, src, n);
    return 0;
}
static int publish(void *ctx, void *key) {
    assert(!ctx && owned && key == vram && !req.data && !memcmp(vram, file, 2050));
    for(unsigned i = 2050; i < sizeof(vram); ++i) assert(vram[i] == 0xcc);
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

int main(void) {
    ovl_bank_options_t opts = {.ram_limit = 16384, .verify_bytes = 37, .timeout_ms = 17,
        .textures = {NULL, reserve, copy, publish, release}};
    ovl_bank_asset_t row = {.id = 7, .layout = 1, .kind = OVL_BANK_DATA, .span = 4096,
        .bytes = 2050, .encoded = 2050, .alignment = 32};
    memset(file, 0x5a, 2050);
    memset(vram, 0xcc, sizeof(vram));
    ovl_sha256_t sha;
    ovl_sha256_init(&sha);
    ovl_sha256_update(&sha, file, 2050);
    ovl_sha256_final(&sha, row.sha256);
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
    for(fault = 1; fault <= (KOS_ASSET_CHECKS ? 4 : 3); ++fault) {
        file[0] ^= fault == 3;
        file[4095] = fault == 4;
        assert(ovl_bank_prepare(&b, "/cd/b", &next, &opts) < 0);
        assert(errno == (fault == 1 ? EIO : fault == 2 ? ETIMEDOUT : EILSEQ));
        assert(ovl_bank_activate(&group, b) < 0 && group.active == a);
        assert(!ovl_bank_retire(&b) && !publishes && !owned && !opens);
        file[0] = 0x5a;
        file[4095] = 0;
    }
    fault = 0;
    if(!KOS_ASSET_CHECKS) file[4095] = 1; /* Unused sector padding. */
    assert(!ovl_bank_prepare(&b, "/cd/b", &next, &opts) && publishes == 1);
    assert(!ovl_bank_activate(&group, b));
    assert(ovl_bank_retire(&a) < 0 && errno == EBUSY);
    assert(!ovl_bank_get(&held, 7, &view) && !memcmp(view.data, file, 2050));
    ++held.generation;
    assert(ovl_bank_get(&held, 7, &view) < 0 && errno == EINVAL);
    --held.generation;
    assert(!ovl_bank_release(&held) && !ovl_bank_retire(&a));
    assert(!ovl_bank_deactivate(&group) && !ovl_bank_retire(&b));
    assert(!opens && !owned && !req.data && releases == (KOS_ASSET_CHECKS ? 7 : 6));
    puts("PASS bank preflight, split DMA, guards, short read, timeout, corruption and drain");
}

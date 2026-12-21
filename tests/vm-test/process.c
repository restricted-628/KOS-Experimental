/* SH-4 regression for user return, private translations and the shared pager.
   Uses a synthetic disk. No physical storage is initialized or modified. */
#include <kos.h>
#ifdef TEST_DISC
#include <dc/fs_iso9660.h>
#endif
#include <kos/blockdev.h>
#ifdef TEST_LZ4
#include <kos/vm_lz4.h>
#endif
#include <kos/vm_process.h>
#include <kosh/process.h>
#include <errno.h>
#include <string.h>

#ifdef TEST_DISC
KOS_INIT_FLAGS(INIT_IRQ | INIT_MMU | INIT_CDROM | INIT_FS_NULL | INIT_NO_DCLOAD);
#else
KOS_INIT_FLAGS(INIT_IRQ | INIT_MMU | INIT_FS_NULL | INIT_NO_DCLOAD);
#endif

#define CHECK(x) do { if(!(x)) { \
    dbgio_printf("ISOLATE RESULT FAIL line=%d errno=%d\n", __LINE__, errno); \
    return NULL; } } while(0)

/* Small position-independent SH-4 images, no kernel imports. */
static const uint16_t user[] = {
    0x2542,                 /* mov.l r4,@r5 */
    0xe001, 0xc378,         /* getpid */
    0x2f06,                 /* mov.l r0,@-r15 */
    0xe441, 0xe003, 0xc378, /* putc A */
    0xe002, 0xc378,         /* yield */
    0xe601, 0x4628, 0x4608, 0x4608, /* r6 = 1 << 20 */
    0x4610, 0x8bfd,         /* dt r6 / bf loop, allow timer preemption */
    0x66f6,                 /* mov.l @r15+,r6 */
    0x6452,                 /* mov.l @r5,r4 */
    0x346c,                 /* add r6,r4 */
    0xe000, 0xc378          /* exit with private value + pid */
};
static const uint16_t faults[][4] = {
    {0x6042, 0xe000, 0xc378, 0x0009}, /* read P1 */
    {0x2452, 0xe000, 0xc378, 0x0009}, /* write code */
    {0xc377, 0xe000, 0xc378, 0x0009}, /* try kernel entry trap */
    {0x6042, 0xe000, 0xc378, 0x0009}, /* unmapped U0 */
    {0x6042, 0xe000, 0xc378, 0x0009}  /* stack guard */
};
static const uint32_t args[] = {
    0x8c010000, VM_PROCESS_CODE, 0, 0x10400000, VM_PROCESS_TOP - 8192
};
static const uint32_t expected[] = {
    EXC_DATA_ADDRESS_READ, EXC_DTLB_PV_WRITE, EXC_TRAPA,
    EXC_DTLB_MISS_READ, EXC_DTLB_MISS_READ
};
static const uint16_t paged[] = {
    0x6642,                 /* mov.l @r4,r6 (virgin swap) */
    0xe72a, 0x2472,         /* mov #42,r7 / mov.l r7,@r4 */
    0x6752, 0x6072,         /* mov.l @r5,r7 / mov.l @r7,r0 (evict) */
    0x6442, 0x346c,         /* mov.l @r4,r4 (reload) / add r6,r4 */
    0xe000, 0xc378
};

static unsigned char disk[8192];
static unsigned reads, writes, flushes;
static bool fail_flush;
#ifdef TEST_DISC
static vm_process_shared_t view;
static bool pinned;
#endif
static uint64_t count(const kos_blockdev_t *d) {
    (void)d;
    return sizeof(disk) / 512;
}
static int read_page(const kos_blockdev_t *d, uint64_t block, size_t n, void *buf) {
    (void)d;
    if(block || n != 8 || irq_inside_int())
        return -1;
    ++reads;
    memcpy(buf, disk, 4096);
    return 0;
}
static int write_page(const kos_blockdev_t *d, uint64_t block, size_t n, const void *buf) {
    (void)d;
    vm_process_info_t info;
    if(block || n != 8 || irq_inside_int() ||
       vm_process_snapshot(thd_current->tid, &info) != 1 ||
       info.asid == 224 || info.demand_pages != 2 || info.frame_limit != 1 ||
       info.resident_pages != 1 || info.page_loads != 1)
        return -1;
#ifdef TEST_DISC
    if(view.file) {
        int error;
        if(vm_file_evict(view.file, 0) != -1 || errno != EBUSY ||
           vm_file_close(view.file, &error) != -1 || errno != EBUSY)
            return -1;
        pinned = true;
    }
#endif
    ++writes;
    memcpy(disk, buf, 4096);
    return 0;
}
static int flush(kos_blockdev_t *d) {
    (void)d;
    ++flushes;
    if(fail_flush) {
        errno = EIO;
        return -1;
    }
    return 0;
}

static vm_process_image_t image = {
    .name = "test", .code = user, .code_bytes = sizeof(user),
    .stack_bytes = 4096, .bss_bytes = 4096
};

static void *run(void *arg) {
    vm_process_image_t img = image;
    img.argument = (uintptr_t)arg;
    vm_process_result_t r;
    CHECK(!vm_process_run(&img, &r));
    CHECK(!r.exception && r.pid && r.status == img.argument + r.pid &&
          r.length == 1 && r.output[0] == 'A');
    return arg;
}

#ifdef TEST_DISC
/* Write a private byte, yield, then check the original and private byte.
   A peer using a different value must never see that store. */
static const uint16_t copy_byte[] = {
    0x6640, 0x666c,         /* mov.b @r4,r6 / extu.b r6,r6 */
    0x6752, 0x2470,         /* mov.l @r5,r7 / mov.b r7,@r4 */
    0xe002, 0xc378,         /* yield */
    0x6440, 0x346c,         /* mov.b @r4,r4 / add r6,r4 */
    0xe000, 0xc378
};
static void *writer(void *arg) {
    uint32_t value = (uintptr_t)arg;
    vm_process_image_t img = {.name = "cow", .code = copy_byte,
        .code_bytes = sizeof(copy_byte), .stack_bytes = 4096,
        .argument = VM_PROCESS_SHARED, .data = &value, .data_bytes = sizeof(value)};
    vm_process_result_t r;
    CHECK(!vm_process_run_shared(&img, &view, &r));
    CHECK(!r.exception && r.status == 0x9b + value);
    return arg;
}
#endif

static void *test(void *arg) {
    mmucontext_t *c = mmu_context_create(224);
    CHECK(c);
    {
        irq_disable_scoped();
        mmu_use_table(c);
        mmu_switch_context(c);
    }
    kthread_t *a = thd_create(0, run, (void *)42);
    kthread_t *b = thd_create(0, run, (void *)53);
    void *x, *y;
    CHECK(a && b && !thd_join(a, &x) && !thd_join(b, &y));
    CHECK(x == (void *)42 && y == (void *)53 && mmu_cxt_current == c);
    vm_process_result_t r;
    for(unsigned i = 0; i < sizeof(args) / sizeof(*args); ++i) {
        vm_process_image_t img = { .name = "fault", .code = faults[i],
            .code_bytes = sizeof(faults[i]), .stack_bytes = 4096, .argument = args[i] };
        CHECK(!vm_process_run(&img, &r) && r.exception == expected[i]);
        CHECK(mmu_cxt_current == c);
    }
    kos_blockdev_t dev = {.l_block_size = 9, .read_blocks = read_page,
        .write_blocks = write_page, .count_blocks = count, .flush = flush};
    memset(disk, 0x55, sizeof(disk));
    uint32_t page2 = VM_PROCESS_PAGED + 4096;
    vm_process_paging_t paging = {.swap = &dev, .options = {
        .bytes = sizeof(disk), .resident_limit = 1, .budget_bytes = 100000}};
    vm_process_image_t img = {.name = "paged", .code = paged, .code_bytes = sizeof(paged),
        .stack_bytes = 4096, .argument = VM_PROCESS_PAGED,
        .data = &page2, .data_bytes = sizeof(page2), .paging = &paging};
    CHECK(!vm_process_run(&img, &r) && !r.exception && r.status == 42);
    CHECK(reads == 1 && writes == 1 && flushes == 1);
#ifdef TEST_LZ4
    vm_lz4_t *store = vm_lz4_create(2, 256);
    CHECK(store);
    paging.swap = vm_lz4_device(store);
    CHECK(!vm_process_run(&img, &r) && !r.exception && r.status == 42);
    vm_lz4_stats_t stats;
    CHECK(!vm_lz4_query(store, &stats) && stats.used_bytes == 256 &&
          stats.reads == 1 && stats.writes == 1 && !stats.raw_pages);
    vm_lz4_destroy(store);
    paging.swap = &dev;
    dbgio_printf("User LZ4 swap PASS\n");
#endif
    fail_flush = true;
    CHECK(!vm_process_run(&img, &r) && r.exception && r.paging_error == EIO);
    CHECK(mmu_cxt_current == c && reads == 1 && writes == 2 && flushes == 2);
#ifdef TEST_DISC
    /* Read the fixture's first byte, then verify write protection. */
    static const uint16_t read_byte[] = {0x6440, 0x644c, 0xe000, 0xc378};
    CHECK(!fs_iso9660_set_backend(FS_ISO9660_BACKEND_DIRECT));
    paging.path = "/cd/VM4DATA.BIN";
    paging.swap = NULL;
    img.code = read_byte;
    img.code_bytes = sizeof(read_byte);
    CHECK(!vm_process_run(&img, &r) && !r.exception && r.status == 0x9b);
    img.code = paged;
    img.code_bytes = sizeof(paged);
    CHECK(!vm_process_run(&img, &r) && r.exception == EXC_DTLB_PV_WRITE);
    dbgio_printf("User ISO read and protection PASS\n");
    vm_space_t *space = vm_space_create(c, (void *)0x18000000, 8192);
    paging.options.resident_limit = 2;
    CHECK(space && !vm_file_open(space, paging.path, &paging.options, &view.file));
    view.count = 2;
    img.paging = NULL;
    img.argument = VM_PROCESS_SHARED;
    img.code = read_byte;
    img.code_bytes = sizeof(read_byte);
    CHECK(vm_process_run_shared(&img, &view, &r) < 0 && errno == ENOENT);
    CHECK(!vm_file_prefetch(view.file, 0) && !vm_file_prefetch(view.file, 1));
    CHECK(!vm_process_run_shared(&img, &view, &r) && !r.exception && r.status == 0x9b);
    img.code = copy_byte;
    img.code_bytes = sizeof(copy_byte);
    CHECK(!vm_process_run_shared(&img, &view, &r) && r.exception == EXC_DTLB_PV_WRITE);
    view.private_pages = 1;
    const kthread_attr_t attr = {.stack_size = 32768};
    a = thd_create_ex(&attr, writer, (void *)17);
    b = thd_create_ex(&attr, writer, (void *)29);
    CHECK(a && b && !thd_join(a, &x) && !thd_join(b, &y));
    CHECK(x == (void *)17 && y == (void *)29);
    static const uint16_t two_stores[] = {0x2452, 0x6752, 0x2752, 0xe000, 0xc378};
    page2 = VM_PROCESS_SHARED + 4096;
    img.code = two_stores;
    img.code_bytes = sizeof(two_stores);
    CHECK(!vm_process_run_shared(&img, &view, &r) && r.exception &&
          r.paging_error == ENOSPC && r.address == page2);
    /* Keep a shared view live during private swap I/O. The block callback
       checks that neither eviction nor close can take the borrowed frame. */
    fail_flush = false;
    paging.path = NULL;
    paging.swap = &dev;
    paging.options.resident_limit = 1;
    page2 = VM_PROCESS_PAGED + 4096;
    img.argument = VM_PROCESS_PAGED;
    img.paging = &paging;
    img.code = paged;
    img.code_bytes = sizeof(paged);
    CHECK(!vm_process_run_shared(&img, &view, &r) && !r.exception && pinned && r.status == 42);
    CHECK(*(volatile uint8_t *)0x18000000 == 0x9b);
    int error;
    CHECK(!vm_file_evict(view.file, 0) && !vm_file_close(view.file, &error) && !error);
    CHECK(!vm_space_destroy(space));
    dbgio_printf("User file sharing and copy-on-write PASS\n");
#ifdef TEST_ELF
    vm_process_elf_t elf = {.path = "/cd/VM4DATA.BIN", .stack_bytes = 4096,
        .budget_bytes = 100000, .resident_limit = 2, .argument = 5};
    CHECK(vm_process_run_elf(&elf, &r) < 0 && errno == ENOEXEC);
    elf.path = "/cd/USER.ELF";
    CHECK(vm_process_run_elf(&elf, &r) < 0 && errno == EINVAL);
    elf.resident_limit = 3;
    CHECK(!vm_process_run_elf(&elf, &r) && !r.exception && r.status == 42);
    CHECK(mmu_cxt_current == c);
    dbgio_printf("User ELF demand and return PASS\n");
#endif
#endif
    kosh_console_t *console = kosh_console_create(48, 8);
    kosh_process_t binding = {0};
    CHECK(console && !kosh_process_attach(&binding, console, &image, 1));
    CHECK(!kosh_console_run(console, "run test"));
    CHECK(kosh_console_run(console, "run missing") < 0);
    kosh_process_detach(&binding);
    CHECK(kosh_console_run(console, "run test") < 0);
    CHECK(!kosh_console_destroy(console));
    CHECK(run(arg) == arg);
    mmu_context_destroy(c);
    dbgio_printf("ISOLATE RESULT PASS processes=2 faults=5 paging=2 kosh=1\n");
    return arg;
}

int main(void) {
    dbgio_dev_select("scif");
    dbgio_set_irq_usage(0);
    const kthread_attr_t attr = {.stack_size = 65536};
    kthread_t *carrier = thd_create_ex(&attr, test, (void *)67);
    if(!carrier || thd_join(carrier, NULL))
        dbgio_printf("ISOLATE RESULT FAIL carrier\n");
    return 0;
}

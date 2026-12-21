/* Use the production ELF parser, VFS and descriptor transfer. Only the
   direct-disc identity check and final user-mode dispatch are substitutes. */
#include "vm-elf.c"

int fs_iso9660_validate_demand_source(file_t fd) {
    CHECK(fd != FILEHND_INVALID);
    return 0;
}

struct process { bool launched; };
static struct process carrier;

int vm_process_claim(struct process **out) {
    *out = &carrier;
    carrier.launched = false;
    return 0;
}

int vm_process_complete(struct process *p, int rc, vm_process_result_t *result) {
    CHECK(p == &carrier && !source_refs);
    if(rc == 0)
        result->status = p->launched;
    return rc;
}

int vm_process_launch(struct process *p, const vm_process_image_t *image,
                      const vm_process_shared_t *view, file_t *fd) {
    CHECK(!view && image->entry_offset == 2 && image->code_bytes == 12292);
    CHECK(image->data_bytes == 4 && image->bss_bytes == 4);
    uint32_t data;
    CHECK(fs_read(*fd, &data, 4) == 4 && data == 31);
    vm_file_t *f;
    if(vm_file_open_image(file_space, fd, &image->paging->options, &f) < 0)
        return -1;
    CHECK(*fd == FILEHND_INVALID && f->info.offset == 128);
    CHECK(!vm_file_prefetch(f, 3));
    CHECK(!memcmp(f->region->pages[3].backing, "tail\0", 5));
    int error;
    CHECK(!vm_file_close(f, &error) && !error);
    p->launched = true;
    return 0;
}

static void elf_tail(const unsigned char *page, size_t n) {
    CHECK(n == 4096 && !memcmp(page, "tail", 4));
    for(size_t i = 4; i < n; ++i)
        CHECK(!page[i]);
}

static void image_tests(void) {
    file_setup();
    check_page = elf_tail;
    unsigned char input[20000] = {0};
    elf_source = input;
    vm_process_elf_t program = {.path = "/source/data", .resident_limit = 3,
        .budget_bytes = 100000, .stack_bytes = 4096};
    vm_process_result_t result = {0};
    for(int i = 0; i < 19; ++i) {
        elf_hdr_t h = {.ident = "\177ELF\1\1\1", .machine = EM_SH, .type = 2,
            .version = 1, .flags = 9, .entry = VM_PROCESS_CODE + 2, .phoff = 52,
            .ehsize = 52, .phentsize = 32, .phnum = 2};
        program_header_t ph[] = {
            {1, 128, VM_PROCESS_CODE, 0, 12292, 12292, 5, 128},
            {1, 12544, VM_PROCESS_DATA, 0, 4, 8, 6, 128}
        };
        int error = ENOEXEC;
        switch(i) {
            case 0: h.ident[5] = 2; break;
            case 1: h.machine = 3; break;
            case 2: h.flags = 1; break;
            case 3: h.entry++; break;
            case 4: h.entry = VM_PROCESS_CODE + 12292; break;
            case 5: h.phoff = UINT32_MAX; break;
            case 6: h.phnum = 17; break;
            case 7: ph[1].type = 3; break;
            case 8: ph[1] = ph[0]; break;
            case 9: ph[0].flags = 7; break;
            case 10: ph[0].offset = UINT32_MAX; break;
            case 11: ph[1].memsz = 3; break;
            case 12: ph[1].offset = 128; break;
            case 13: ph[0].align = 7; break;
            case 14: ph[0].offset++; break;
            case 15: read_delta = -1; break;
            case 16: program.resident_limit = 2; error = EINVAL; break;
            case 17: source_stat_error = EIO; error = EIO; break;
            case 18: error = 0; break;
        }
        memcpy(input, &h, sizeof(h));
        memcpy(input + 52, ph, sizeof(ph));
        memcpy(input + 128 + 12288, "tail", 4);
        input[12544] = 31;
        int rc = vm_process_run_elf(&program, &result);
        CHECK(error ? rc < 0 && errno == error : !rc && result.status == 1);
        CHECK(source_opens == source_closes && !source_refs);
        read_delta = source_stat_error = 0;
        program.resident_limit = 3;
    }
    elf_source = NULL;
    file_end(NULL);
    puts("User ELF validation and descriptor transfer PASS");
}

#ifdef TEST_LZ4
#include <kos/vm_lz4.h>
static void lz4_tests(void) {
    CHECK(!vm_lz4_create(SIZE_MAX, 256) && !vm_lz4_create(2, 257));
    vm_lz4_t *s = vm_lz4_create(3, 4096 + 256);
    CHECK(s);
    kos_blockdev_t *d = vm_lz4_device(s);
    unsigned char zero[4096] = {0}, noise[4096], dst[4096];
    uint32_t state = 1;
    for(size_t i = 0; i < sizeof(noise); ++i) {
        state = state * 1664525u + 1013904223u;
        noise[i] = state >> 24;
    }
    CHECK(d->count_blocks(d) == 24 && !d->flush(d));
    CHECK(d->read_blocks(d, 0, 8, dst) < 0 && errno == ENOENT);
    CHECK(d->write_blocks(d, 1, 8, zero) < 0 && errno == EINVAL);
    CHECK(d->read_blocks(d, 24, 8, dst) < 0 && errno == EINVAL);
    CHECK(!d->write_blocks(d, 0, 8, zero));
    CHECK(!d->write_blocks(d, 8, 8, noise));
    CHECK(d->write_blocks(d, 0, 8, noise) < 0 && errno == ENOSPC);
    CHECK(!d->read_blocks(d, 0, 8, dst) && !memcmp(dst, zero, 4096));
    CHECK(!d->read_blocks(d, 8, 8, dst) && !memcmp(dst, noise, 4096));
    vm_lz4_stats_t stats;
    CHECK(!vm_lz4_query(s, &stats) && stats.stored_pages == 2 && stats.raw_pages == 1 &&
          stats.used_bytes == stats.capacity && stats.reads == 2 && stats.writes == 2);
    for(unsigned i = 0; i < 256; ++i) {
        memcpy(zero, noise, i * 16);
        CHECK(!d->write_blocks(d, 8, 8, zero));
        CHECK(!d->read_blocks(d, 8, 8, dst) && !memcmp(dst, zero, 4096));
    }
    vm_lz4_destroy(s);

    /* A failed store must retain the dirty VM page for a checked retry. */
    file_setup();
    check_page = NULL;
    s = vm_lz4_create(2, 256);
    CHECK(s);
    vm_file_t *f;
    vm_file_options_t options = {.bytes = 8192, .resident_limit = 1,
                                 .budget_bytes = 100000};
    CHECK(!vm_file_open_blockdev(file_space, vm_lz4_device(s), &options,
                                 VM_BACKING_SWAP, &f));
    CHECK(!vm_file_prefetch(f, 0));
    vm_page_t *page = f->region->pages;
    CHECK(!mutex_lock(&file_space->mutex));
    CHECK(!vm_file_dirty_locked(f, 0));
    CHECK(!mutex_unlock(&file_space->mutex));
    memcpy(page->backing, noise, sizeof(noise));
    CHECK(vm_file_evict(f, 0) < 0 && errno == ENOSPC);
    CHECK(page->dirty && !page->stored && !memcmp(page->backing, noise, sizeof(noise)));
    CHECK(!mutex_lock(&file_space->mutex));
    CHECK(!vm_file_dirty_locked(f, 0));
    CHECK(!mutex_unlock(&file_space->mutex));
    memset(page->backing, 0, 4096);
    CHECK(!vm_file_evict(f, 0) && page->stored && !page->backing);
    CHECK(!vm_file_prefetch(f, 0) && !page->dirty);
    file_end(f);
    vm_lz4_destroy(s);
    puts("LZ4 swap growth, raw fallback and atomic ENOSPC PASS");
}
#endif

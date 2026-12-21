/* KallistiOS ##version##
   Fixed-address SH-4 process images. No kernel imports or relocations. */
#include "vm-file-internal.h"
#include "vm-image.h"
#include "vm-demand-source-private.h"
#include <kos/elf.h>
#include <fcntl.h>
#include <string.h>

typedef struct {
    uint32_t type, offset, virt, phys, filesz, memsz, flags, align;
} program_header_t;

_Static_assert(sizeof(elf_hdr_t) == 52 && sizeof(program_header_t) == 32,
               "ELF32 layout");

static int read_at(file_t fd, uint32_t offset, void *dst, size_t bytes) {
    if(fs_seek(fd, offset, SEEK_SET) != (off_t)offset)
        return vm_error(EIO);
    ssize_t n = fs_read(fd, dst, bytes);
    if(n < 0)
        return -1;
    return (size_t)n == bytes ? 0 : vm_error(ENOEXEC);
}

static int load(struct process *p, file_t *fd, const vm_process_elf_t *program) {
    elf_hdr_t h;
    program_header_t text = {0}, data = {0};
    int64_t size = fs_total64(*fd);
    if(size < 0)
        return -1;
    if(size < (int64_t)sizeof(h) || size > INT32_MAX)
        return vm_error(ENOEXEC);
    if(read_at(*fd, 0, &h, sizeof(h)) < 0)
        return -1;
    /* ET_EXEC with EF_SH4. Only the program table controls loading. */
    if(memcmp(h.ident, "\177ELF\1\1\1", 7) || h.machine != EM_SH ||
       h.type != 2 || h.version != EV_CURRENT || h.flags != 9 ||
       h.ehsize != sizeof(h) || h.phentsize != sizeof(program_header_t) ||
       !h.phnum || h.phnum > 16 || h.phoff < sizeof(h) ||
       h.phoff > size || h.phnum * h.phentsize > size - h.phoff)
        return vm_error(ENOEXEC);
    for(unsigned i = 0; i < h.phnum; ++i) {
        program_header_t ph;
        if(read_at(*fd, h.phoff + i * sizeof(ph), &ph, sizeof(ph)) < 0)
            return -1;
        if(!ph.type) /* PT_NULL */
            continue;
        if(ph.type != 1 || !ph.memsz || ph.filesz > ph.memsz ||
           ph.memsz > VM_PROCESS_DATA - VM_PROCESS_CODE ||
           ph.offset > size || ph.filesz > size - ph.offset ||
           (ph.align > 1 && ((ph.align & (ph.align - 1)) ||
            ((ph.virt ^ ph.offset) & (ph.align - 1)))))
            return vm_error(ENOEXEC);
        if(ph.virt == VM_PROCESS_CODE && ph.flags == 5 && !text.memsz &&
           ph.filesz == ph.memsz && !(ph.filesz & 1))
            text = ph;
        else if(ph.virt == VM_PROCESS_DATA && ph.flags == 6 && !data.memsz)
            data = ph;
        else
            return vm_error(ENOEXEC);
    }
    if((h.entry & 1) || h.entry - VM_PROCESS_CODE >= text.filesz ||
       (data.filesz && text.offset < data.offset + data.filesz &&
        data.offset < text.offset + text.filesz))
        return vm_error(ENOEXEC);

    /* A retried delayed branch, its slot and a literal can span three
       pages. A smaller FIFO could keep evicting the instruction to retry. */
    size_t pages = (text.filesz + VM_PAGE_BYTES - 1) / VM_PAGE_BYTES;
    if(program->resident_limit < (pages < 3 ? pages : 3) ||
       program->resident_limit > pages)
        return vm_error(EINVAL);
    if(data.filesz && fs_seek(*fd, data.offset, SEEK_SET) != (off_t)data.offset)
        return vm_error(EIO);
    vm_process_paging_t paging = {.options = {
        .offset = text.offset, .bytes = text.filesz,
        .resident_limit = program->resident_limit, .budget_bytes = program->budget_bytes
    }};
    vm_process_image_t image = {
        .name = program->path, .code_bytes = text.filesz,
        .entry_offset = h.entry - VM_PROCESS_CODE, .data_bytes = data.filesz,
        .bss_bytes = data.memsz - data.filesz, .stack_bytes = program->stack_bytes,
        .argument = program->argument, .paging = &paging
    };
    return vm_process_launch(p, &image, program->shared, fd);
}

int vm_process_run_elf(const vm_process_elf_t *program, vm_process_result_t *result) {
    struct process *p;
    if(!program || !program->path || !result)
        return vm_error(EINVAL);
    if(vm_process_claim(&p) < 0)
        return -1;
    file_t fd = fs_open(program->path, O_RDONLY);
    if(fd == FILEHND_INVALID)
        return vm_process_complete(p, -1, result);
    int rc = fs_iso9660_validate_demand_source(fd);
    if(!rc)
        rc = load(p, &fd, program);
    if(fd != FILEHND_INVALID) {
        int error = errno;
        fs_close(fd);
        errno = error;
    }
    return vm_process_complete(p, rc, result);
}

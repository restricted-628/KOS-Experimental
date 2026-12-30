/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black
*/
#include <kos/asset_checks.h>
#include <kos/overlay.h>
#include <kos/vm_exec.h>
#include <kos/cache.h>
#include <kos/fs.h>
#include <kos/irq.h>
#include <kos/mutex.h>
#include <arch/arch.h>
#include <arch/stack.h>
#include <dc/fs_iso9660.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "package.h"

struct ovl_slot {
    mutex_t mutex;
    ovl_slot_options_t options;
    ovl_token_t *tokens;
    ovl_expected_t identity;
    uint64_t generation;
    uint32_t entry_offset;
    uint32_t *hooks;
    size_t fini_count;
    bool active, operation;
    bool translated, cleanup_pending;
    vm_exec_region_t *region;
    vm_exec_load_t *load;
};

static int error(int code) {
    errno = code;
    return -1;
}

static int eligible(void) {
    uint32_t sr;
    __asm__ volatile("stc sr, %0" : "=r"(sr));
    return irq_inside_int() || (sr & 0x100000f0u) ? error(EPERM) : 0;
}

/* Direct P1/P2 aliases only. Excluding translated aliases, overlapping slots
   and unreserved heap/stack storage remains an explicit caller obligation. */
static bool aliases(const ovl_slot_options_t *o, const void *pointer, size_t n) {
    /* A translated execution address says nothing about physical backing. */
    uintptr_t address = (uintptr_t)pointer;
    if(!n) return false;
    if(n - 1 > UINTPTR_MAX - address) return true;
    if((uintptr_t)o->base < 0x80000000u)
        return address < (uintptr_t)o->base + o->bytes &&
               address + n - 1 >= (uintptr_t)o->base;
    if(address < 0x80000000u || address >= 0xc0000000u) return false;
    uintptr_t physical = address & 0x1fffffffu;
    uintptr_t base = (uintptr_t)o->base & 0x1fffffffu;
    return physical < base + o->bytes && n > (physical < base ? base - physical : 0);
}

/* Once operation is owned, this normal untimed lock cannot fail under the
   live-owner/no-foreign-error-wake contract (the same restriction as VM4).
   In particular, do not release operation before callbacks/cleanup retire. */
static void finish_lock(ovl_slot_t *slot) {
    int status = mutex_lock(&slot->mutex);
    assert(status == 0);
    (void)status;
}

int ovl_slot_create(const ovl_slot_options_t *options, ovl_slot_t **out) {
    if(eligible() < 0) return -1;
    if(!options || !out) return error(EINVAL);
    uintptr_t base = (uintptr_t)options->base;
    uintptr_t top = _arch_mem_top;
    if(base < 0x8c000000u || base >= top || (base & 31) ||
       !options->bytes || (options->bytes & 31) ||
       options->bytes > OVL_MAX_SLOT_BYTES ||
       top - base < THD_KERNEL_STACK_SIZE ||
       options->bytes > top - base - THD_KERNEL_STACK_SIZE ||
       aliases(options, options, sizeof(*options)) ||
       aliases(options, out, sizeof(*out)) ||
       aliases(options, (const void *)options->observer, 1) ||
       aliases(options, options->context, 1))
        return error(EINVAL);
    ovl_slot_t *slot = calloc(1, sizeof(*slot));
    if(!slot) return error(ENOMEM);
    if(aliases(options, slot, sizeof(*slot))) {
        free(slot);
        return error(EINVAL);
    }
    slot->options = *options;
    if(mutex_init(&slot->mutex, MUTEX_TYPE_NORMAL) < 0) {
        int saved = errno;
        free(slot);
        return error(saved);
    }
    *out = slot;
    return 0;
}

int ovl_acquire(ovl_slot_t *slot, ovl_token_t *token, ovl_view_t *view) {
    if(eligible() < 0) return -1;
    if(!slot || !token || !view ||
       aliases(&slot->options, token, sizeof(*token)) ||
       aliases(&slot->options, view, sizeof(*view)))
        return error(EINVAL);
    if(mutex_lock(&slot->mutex) < 0) return -1;
    int code = 0;
    if(slot->operation || token->_slot || token->_next || token->_generation)
        code = EBUSY;
    else if(!slot->active)
        code = ENOENT;
    else if(slot->translated && vm_exec_check_context(slot->region) < 0)
        code = errno;
    else {
        *token = (ovl_token_t){ slot, slot->tokens, slot->generation };
        slot->tokens = token;
        *view = (ovl_view_t){
            .base = slot->options.base, .bytes = slot->options.bytes,
            .entry = (ovl_entry_t)((uintptr_t)slot->options.base + slot->entry_offset),
            .generation = slot->generation, .identity = slot->identity
        };
    }
    mutex_unlock(&slot->mutex);
    return code ? error(code) : 0;
}

static int unlink_token(ovl_slot_t *slot, ovl_token_t *token) {
    int code = 0;
    ovl_token_t **link = &slot->tokens;
    while(*link && *link != token) link = &(*link)->_next;
    if(slot->operation)
        code = EBUSY;
    else if(!*link || token->_slot != slot || token->_generation != slot->generation)
        code = EINVAL;
    else {
        *link = token->_next;
        *token = (ovl_token_t){0};
    }
    return code;
}

int ovl_release(ovl_slot_t *slot, ovl_token_t *token) {
    if(eligible() < 0) return -1;
    if(!slot || !token || aliases(&slot->options, token, sizeof(*token)))
        return error(EINVAL);
    if(mutex_lock(&slot->mutex) < 0) return -1;
    int code = unlink_token(slot, token);
    mutex_unlock(&slot->mutex);
    return code ? error(code) : 0;
}

int ovl_call(ovl_slot_t *slot, const ovl_expected_t *expected,
             void *context, int *returned) {
    ovl_token_t token = {0};
    ovl_view_t view;
    if(!slot || !expected || !returned ||
       aliases(&slot->options, expected, sizeof(*expected)) ||
       aliases(&slot->options, returned, sizeof(*returned)) ||
       (context && aliases(&slot->options, context, 1)))
        return error(EINVAL);
    if(ovl_acquire(slot, &token, &view) < 0)
        return -1;
    bool match = view.identity.member_id == expected->member_id &&
                 view.identity.package_bytes == expected->package_bytes;
    int value = match ? view.entry(context) : 0;

    /* The private token excludes replacement. Retire it before its stack
       storage expires, including on a catalog mismatch. */
    finish_lock(slot);
    int code = unlink_token(slot, &token);
    mutex_unlock(&slot->mutex);
    assert(!code);
    if(code || !match)
        return error(code ? code : EINVAL);
    *returned = value;
    return 0;
}

static int claim(ovl_slot_t *slot, bool load) {
    if(mutex_lock(&slot->mutex) < 0) return -1;
    int code = 0;
    if(slot->operation || slot->tokens || (load && slot->cleanup_pending)) code = EBUSY;
    else if(load && slot->generation == UINT64_MAX) code = EOVERFLOW;
    else slot->operation = true;
    mutex_unlock(&slot->mutex);
    return code ? error(code) : 0;
}

/* Stable SH-4 debugger rendezvous. Break at the first instruction so
   r4/r5/r6 contain the base, member number and load flag. */
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noipa))
#endif
__attribute__((noinline, used))
void ovl_debug_event(void *base, uint32_t member_id, int loaded) {
    __asm__ volatile("" : : "r"(base), "r"(member_id), "r"(loaded));
}

static void notify(ovl_slot_t *slot, bool loaded) {
    if(slot->options.observer)
        slot->options.observer(slot, loaded, slot->options.context);
}

/* Snapshot all targets before the first call. The image can write its
   data segment, so never consult its finalizer table again on unload. */
static bool copy_hooks(const ovl_package_t *p, uint32_t *out, const void *base,
                       uint32_t offset, uint32_t count) {
    if(!count) return true;
    /* Capture each aligned entry once from the newly published mapping.
       Keep the load and validation together, including across page faults. */
    const volatile uint32_t *table = (const volatile uint32_t *)((const uint8_t *)base + offset);
    for(uint32_t i = 0; i < count; ++i) {
        uint32_t address = table[i];
        out[i] = address;
        uint32_t relative = address - p->base;
        if(relative >= p->slot_bytes || (address & 1)) return false;
        /* The packer checked executable coverage. */
        if(!KOS_ASSET_CHECKS) continue;
        bool found = false;
        for(uint32_t j = 0; j < p->count; ++j) {
            const ovl_segment_t *s = &p->segments[j];
            if((s->permissions & 1) && s->file_bytes >= 2 &&
               relative >= s->memory_offset &&
               relative - s->memory_offset <= s->file_bytes - 2) {
                found = true;
                break;
            }
        }
        if(!found) return false;
    }
    return true;
}

static void leave_image(ovl_slot_t *slot) {
    while(slot->fini_count) {
        uintptr_t target = slot->hooks[--slot->fini_count];
        ((void (*)(void))target)();
    }
    free(slot->hooks);
    slot->hooks = NULL;
    ovl_debug_event(slot->options.base, slot->identity.member_id, 0);
    notify(slot, false);
}

int ovl_slot_create_vm(vm_space_t *space, const ovl_slot_options_t *options,
                        ovl_slot_t **out) {
    if(eligible() < 0) return -1;
    if(!space || !options || !out) return error(EINVAL);
    ovl_slot_t *slot = calloc(1, sizeof(*slot));
    if(!slot) return error(ENOMEM);
    slot->options = *options;
    slot->translated = true;
    if(mutex_init(&slot->mutex, MUTEX_TYPE_NORMAL) < 0) {
        int saved = errno;
        free(slot);
        return error(saved);
    }
    if(vm_exec_reserve(space, options->base, options->bytes, &slot->region) < 0) {
        int saved = errno;
        mutex_destroy(&slot->mutex);
        free(slot);
        return error(saved);
    }
    *out = slot;
    return 0;
}

/* Operation remains owned across all fallible cleanup. Abort can preserve a
   PREPARED old image, so retire explicitly even after a successful abort. */
static int retire_vm(ovl_slot_t *slot) {
    if(slot->load && vm_exec_abort(&slot->load) < 0) return -1;
    return vm_exec_retire(slot->region);
}

int ovl_unload(ovl_slot_t *slot) {
    if(eligible() < 0) return -1;
    if(!slot) return error(EINVAL);
    if(claim(slot, false) < 0) return -1;
    if(slot->active && slot->translated && slot->fini_count &&
       vm_exec_check_context(slot->region) < 0) {
        int saved = errno;
        finish_lock(slot);
        slot->operation = false;
        mutex_unlock(&slot->mutex);
        return error(saved);
    }
    if(slot->active) leave_image(slot);
    int code = slot->translated && retire_vm(slot) < 0 ? errno : 0;
    finish_lock(slot);
    slot->active = false;
    slot->cleanup_pending = code != 0;
    slot->operation = false;
    mutex_unlock(&slot->mutex);
    return code ? error(code) : 0;
}

int ovl_slot_destroy(ovl_slot_t *slot) {
    if(eligible() < 0) return -1;
    if(!slot) return error(EINVAL);
    if(mutex_lock(&slot->mutex) < 0) return -1;
    bool busy = slot->operation || slot->active || slot->tokens || slot->cleanup_pending;
    mutex_unlock(&slot->mutex);
    if(busy) return error(EBUSY);
    if(slot->region && vm_exec_destroy(&slot->region) < 0) return -1;
    if(mutex_destroy(&slot->mutex) < 0) return -1;
    free(slot);
    return 0;
}

/* Both sources use the same bounded sequential reader and admission path. */
static int read_exact(file_t fd, const uint8_t **memory, uint8_t *buffer, size_t bytes) {
    if(*memory) {
        memcpy(buffer, *memory, bytes);
        *memory += bytes;
        return 0;
    }
    while(bytes) {
        ssize_t count = fs_read(fd, buffer, bytes);
        if(count < 0) return -1; /* Even a partially modified buffer is unusable. */
        if(!count || (size_t)count > bytes) return error(EIO);
        buffer += count;
        bytes -= (size_t)count;
    }
    return 0;
}

static bool source_path(const char *path) {
    if(strncmp(path, "/cd/", 4)) return false;
    const char *part = path + 4;
    for(;;) {
        const char *end = strchr(part, '/');
        size_t n = end ? (size_t)(end - part) : strlen(part);
        if(!n || (n == 1 && part[0] == '.') ||
           (n == 2 && part[0] == '.' && part[1] == '.')) return false;
        if(!end) return true;
        part = end + 1;
    }
}

static int scatter_vm(ovl_slot_t *slot, const ovl_package_t *package,
                       uint32_t offset, const uint8_t *data, size_t bytes) {
    uint32_t end = offset + (uint32_t)bytes;
    for(uint32_t i = 0; i < package->count; ++i) {
        const ovl_segment_t *s = &package->segments[i];
        uint32_t first = offset > s->file_offset ? offset : s->file_offset;
        uint32_t last = s->file_offset + s->file_bytes;
        if(last > end) last = end;
        if(first < last && vm_exec_write(slot->load,
                s->memory_offset + first - s->file_offset,
                data + (first - offset), last - first) < 0)
            return -1;
    }
    return 0;
}

static int load_image(ovl_slot_t *slot, const char *path, const uint8_t *memory,
                      size_t bytes, const ovl_expected_t *expected, ovl_load_result_t *result) {
    if(eligible() < 0) return -1;
    if(!slot || (!path && !memory) || !expected || !result ||
       (memory && (bytes != expected->package_bytes || aliases(&slot->options, memory, bytes))) ||
       aliases(&slot->options, path, 1) ||
       aliases(&slot->options, expected, sizeof(*expected)) ||
       aliases(&slot->options, result, sizeof(*result)))
        return error(EINVAL);
    /* Inputs remain immutable/resident through return; make identity independent
       of output before any mutation or notification. */
    ovl_expected_t wanted = *expected;
    *result = (ovl_load_result_t){0};
    size_t path_bytes = path ? strnlen(path, PATH_MAX) : 0;
    int code = 0;
    if((path && (path_bytes == PATH_MAX || !source_path(path) ||
                aliases(&slot->options, path, path_bytes + 1))) ||
       wanted.package_bytes > INT32_MAX || wanted.package_bytes < OVL_HEADER_BYTES)
        code = EINVAL;
    else if(claim(slot, true) < 0)
        code = errno;
    if(code) {
        result->error = code;
        return error(code);
    }

    file_t fd = FILEHND_INVALID;
    uint8_t *staging = NULL;
    uint32_t *hooks = NULL;
    uint8_t prefix[OVL_PREFIX_BYTES];
    ovl_package_t package;
    struct stat status;
    bool destructive = false;
    if(path && fs_iso9660_get_backend() != FS_ISO9660_BACKEND_DIRECT) {
        code = ENOTSUP;
        goto cleanup;
    }
    if(path) {
        staging = aligned_alloc(32, OVL_STAGING_BYTES);
        if(!staging) { code = ENOMEM; goto cleanup; }
    }
    if((staging && aliases(&slot->options, staging, OVL_STAGING_BYTES)) ||
       aliases(&slot->options, prefix, sizeof(prefix)) ||
       aliases(&slot->options, &package, sizeof(package))) {
        code = EINVAL;
        goto cleanup;
    }
    if(path) {
        fd = fs_open(path, O_RDONLY);
        if(fd == FILEHND_INVALID) { code = errno; goto cleanup; }
        if(fs_fstat(fd, &status) < 0) { code = errno; goto cleanup; }
        if(!S_ISREG(status.st_mode) || status.st_size < 0 ||
           (uint64_t)status.st_size != wanted.package_bytes) {
            code = ENOEXEC;
            goto cleanup;
        }
    }
    if(read_exact(fd, &memory, prefix, OVL_HEADER_BYTES) < 0 ||
       ovl_package_header_profile(prefix, (uint32_t)(uintptr_t)slot->options.base,
                          slot->options.bytes, wanted.package_bytes,
                          slot->translated ? OVL_PROFILE_VM : OVL_PROFILE_P1, &package) < 0) {
        code = errno;
        goto cleanup;
    }
    if(package.member_id != wanted.member_id) {
        code = ENOEXEC;
        goto cleanup;
    }
    if(read_exact(fd, &memory, prefix + OVL_HEADER_BYTES,
                  package.count * OVL_DESCRIPTOR_BYTES) < 0 ||
       ovl_package_segments(prefix + OVL_HEADER_BYTES, &package) < 0) {
        code = errno;
        goto cleanup;
    }

    if(package.init_count || package.fini_count) {
        hooks = calloc(package.init_count + package.fini_count, sizeof(*hooks));
        if(!hooks) { code = ENOMEM; goto cleanup; }
    }
    if(slot->translated) {
        uint8_t pages[OVL_MAX_SLOT_BYTES / 4096] = {0};
        for(uint32_t i = 0; i < package.count; ++i) {
            const ovl_segment_t *s = &package.segments[i];
            uint32_t first = s->memory_offset / 4096;
            uint32_t end = (s->memory_offset + s->memory_bytes + 4095) / 4096;
            memset(pages + first, s->permissions, end - first);
        }
        if(vm_exec_prepare(slot->region, pages, slot->options.bytes / 4096,
                            &slot->load) < 0) { code = errno; goto cleanup; }
    }

    /* No future failure may re-admit the retired generation, even if no bytes
       have been overwritten yet. Notifications still see operation owned. */
    destructive = true;
    if(slot->active) leave_image(slot);
    if(slot->translated && vm_exec_begin(slot->load) < 0) {
        code = errno;
        goto cleanup;
    }
    for(uint32_t offset = 0; offset < package.elf_bytes;) {
        size_t bytes = package.elf_bytes - offset;
        /* Resident packages need one scatter pass. Only file reads use the
           bounded staging buffer. */
        if(path && bytes > OVL_STAGING_BYTES) bytes = OVL_STAGING_BYTES;
        const uint8_t *chunk = memory ? memory + offset : staging;
        if(path && read_exact(fd, &memory, staging, bytes) < 0) { code = errno; goto cleanup; }
        if(slot->translated) {
            if(scatter_vm(slot, &package, offset, chunk, bytes) < 0) {
                code = errno;
                goto cleanup;
            }
        }
        else ovl_package_scatter(&package, slot->options.base, offset, chunk, bytes);
        offset += bytes;
    }
    if(slot->translated) {
        for(uint32_t i = 0; i < package.count; ++i) {
            const ovl_segment_t *s = &package.segments[i];
            if(s->memory_bytes > s->file_bytes && vm_exec_zero(slot->load,
                    s->memory_offset + s->file_bytes, s->memory_bytes - s->file_bytes) < 0) {
                code = errno;
                goto cleanup;
            }
        }
    }
    else ovl_package_zero(&package, slot->options.base);

cleanup:
    if(fd != FILEHND_INVALID && fs_close(fd) < 0) {
        result->source_close_error = errno;
        if(!code) code = result->source_close_error;
    }
    free(staging);
    bool cleanup_pending = false;
    if(slot->translated) {
        if(!code && vm_exec_publish(&slot->load) < 0) code = errno;
    }
    if(!code && hooks &&
       (!copy_hooks(&package, hooks, slot->options.base, package.fini_offset, package.fini_count) ||
        !copy_hooks(&package, hooks + package.fini_count, slot->options.base,
                    package.init_offset, package.init_count)))
        code = ENOEXEC;
    if(code) {
        free(hooks);
        if(slot->translated && destructive && retire_vm(slot) < 0) cleanup_pending = true;
    }
    if(!code) {
        if(!slot->translated)
            icache_sync_range((uintptr_t)slot->options.base, slot->options.bytes);
        slot->hooks = hooks;
        slot->fini_count = package.fini_count;
        ovl_debug_event(slot->options.base, wanted.member_id, 1);
        for(uint32_t i = 0; i < package.init_count; ++i) {
            uintptr_t target = hooks[package.fini_count + i];
            ((void (*)(void))target)();
        }
        notify(slot, true);
    }
    finish_lock(slot);
    if(!code) {
        slot->identity = wanted;
        slot->entry_offset = package.entry_offset;
        ++slot->generation;
        slot->active = true;
        result->image_admitted = true;
    }
    else if(destructive)
        slot->active = false;
    slot->cleanup_pending = cleanup_pending;
    slot->operation = false;
    mutex_unlock(&slot->mutex);
    result->error = code;
    return code ? error(code) : 0;
}

int ovl_load(ovl_slot_t *slot, const char *path, const ovl_expected_t *expected,
             ovl_load_result_t *result) {
    return load_image(slot, path, NULL, 0, expected, result);
}

int ovl_load_memory(ovl_slot_t *slot, const void *image, size_t bytes,
                    const ovl_expected_t *expected, ovl_load_result_t *result) {
    return load_image(slot, NULL, image, bytes, expected, result);
}

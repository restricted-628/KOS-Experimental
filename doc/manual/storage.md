# Filesystems and modules

[Manual](../README.md) · [Previous · Virtual memory and overlays](virtual.md) · [Next · G1 and optical media](disc.md)

Use a path when the filesystem should interpret a name. Use a retained descriptor for repeated operations. Use a [sector range](disc.md) only when the application can honor the medium and sector format constraints.

## Choose a namespace

| Source | Entry point | Preparation |
| --- | --- | --- |
| Embedded assets | [ROM disk](../../include/kos/fs_romdisk.h) | Set `KOS_ROMDISK_DIR` in the application Makefile. The generated image is available at `/rd`. |
| Disc files | [ISO9660](../../kernel/arch/dreamcast/include/dc/fs_iso9660.h) | Select the backend before the first mount attempt. See [asynchronous file reads](../../examples/dreamcast/filesystem/iso9660-async). |
| VMU packages | [VMU filesystem](../../kernel/arch/dreamcast/include/dc/fs_vmu.h) | Identify the device and check the [package and file rules](devices.md). |
| Writable memory | [RAM disk](../../include/kos/fs_ramdisk.h) | Budget RAM for files as well as working buffers. |
| Block media | [Block device](../../include/kos/blockdev.h), [FAT](../../addons/libkosfat) and [ext2](../../addons/libkosext2fs) | Initialize the device before mounting it. See [SD](../../examples/dreamcast/filesystem/sd). |

## Close, unmount and unload

For [VFS](../../include/kos/fs.h) reads, handle a short count before issuing the next operation. Do not assume a single call fills the buffer. Stop producers and join outstanding operations before unmounting. If a backend is provided by a [loadable library](../../include/kos/library.h), keep its code resident until the last call, callback and handler reference have returned. Pair `library_open()` with `library_close()`. A saved function pointer alone cannot extend module lifetime.

See [handler references](../../include/kos/nmmgr.h), the [lifetime example](../../examples/dreamcast/basic/fs-lifetime) and the [module examples](../../examples/dreamcast/library).

## Detailed reference

- [Filesystem and handler lifetime](#filesystem-and-handler-lifetime)

## Filesystem and handler lifetime

### Ownership contract

- `nmmgr_lookup_ref()` and `nmmgr_handler_retain()` acquire references to a
  published handler; pair each with `nmmgr_handler_release()`.
- Removal unpublishes first, then waits for retained users. A timed removal
  uses one deadline across wakeups; timeout leaves the handler unpublished and
  still allocated. Release outstanding users, then retry removal. Another
  simultaneous remover receives `EBUSY`.
- Handler storage and associated resources remain caller-owned until removal
  succeeds. The public handler layout is unchanged; lifetime state is held in
  a private allocated sidecar. Registration can now fail on allocation,
  duplicate registration, or duplicate path/type.
- Never remove from a callback retaining that same handler, or while holding a
  lock its users need. Removal is thread-context only. Lifecycle operations
  (mount/unmount/shutdown and module unload) remain caller-serialized.
- VFS open files retain their handler through the final close callback. Each
  descriptor operation also retains its shared open-file wrapper while calling
  the filesystem. Concurrent close detaches the descriptor immediately but
  defers the underlying close until the operation finishes. Path operations
  retain the handler around their callback.
- `dup` and `dup2` update the table under its mutex; `dup2(fd, fd)` does not
  acquire an extra reference. Filesystem callbacks run outside this mutex.
- `fs_open_handle()` transfers ownership only on success. Failure leaves the
  raw handle with the caller; it must not call close on a half-created socket.
  Ordinary `fs_open()` still closes a successfully opened backend handle when
  descriptor assignment fails. In-flight cleanup preserves operation errno.

### Unmount and shutdown

ROMFS, FAT and ext2 unmount detach their private mount entry, drop their own
mutex, and then drain the name-manager reference. Failed removal keeps the
mount reachable for retry. Otherwise final close could deadlock on that mutex.
Static filesystem shutdown paths remove/drain the handler before freeing its
buffers or destroying its locks. Root and `/dev` enumeration copy a pathname
under the name-manager lock instead of walking its mutable list unprotected.

Automatic shutdown first closes existing descriptors, then unloads libraries
while temporary opens are still possible, then stops new descriptor admission
and closes remaining descriptors before shutting down the filesystems.
Hardware, IRQs and scheduling remain available to final close callbacks.
Applications must quiesce their workers before global shutdown; this change
does not implement a general stop-all-threads or asynchronous shutdown service.
Descriptor-table draining currently uses a `FD_SETSIZE` pointer array on the
caller's stack (4 KiB at the default 1024 entries on SH-4).

Export traversal retains tables while inspecting them and checks handler type
before casting. Returned export entries are still borrowed. Exception-context
address lookup searches only static built-in tables without taking a mutex.

### Lifetime limits

- Borrowed `fs_get_handler()`, `fs_get_handle()`, `fs_mmap()`, directory-entry
  pointers, legacy name-manager lookups, and export results do not become
  indefinitely retained. Callers must serialize teardown through their use.
- This is not a full socket/poll concurrency redesign; those legacy borrowed
  handle consumers still require external coordination with close.
- Individual filesystem callbacks still define their own offset/data locking.
  These changes protect lifetime, not atomicity of simultaneous reads/writes.
- Enumeration is memory-safe per call, not a stable snapshot across mount
  changes. Mount/unmount and global shutdown are not reentrant operations.
- A stuck retained user can keep unbounded unmount blocked. Use the timed
  name-manager primitive where the owner needs an explicit deadline/retry.
- Physical VMU/FAT/ext2/optical/network shutdown and media integrity remain
  hardware-validation gates. No performance or real-hardware claim is made.

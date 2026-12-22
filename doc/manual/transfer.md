# DMA, G2 and bridge memory

[Manual](../README.md) · [Previous · G1 and optical media](disc.md) · [Next · Maple, VMU and system devices](devices.md)

Choose the transfer API by the device that moves the bytes. A CPU pointer alone cannot identify an eligible bus address.

| Path | Use | Ownership to track |
| --- | --- | --- |
| [SH-4 DMAC](../../kernel/arch/dreamcast/include/dc/dmac.h) | CPU-side DMA | Channel, endpoints and cache lines |
| [PVR DMA](../../kernel/arch/dreamcast/include/dc/pvr/pvr_dma.h) | Submit or upload graphics data | Source and transfer, then rendering consumers |
| [G1](disc.md) | Optical data or ATA | Drive command, shared controller and destination |
| [G2](../../kernel/arch/dreamcast/include/dc/g2bus.h) | Peripheral transfers | Channel, peripheral range, callback and any bridge lease |
| [SPU](../../kernel/arch/dreamcast/include/dc/spu.h) | Wave RAM | Upload and subsequent audio playback |
| [Store queues](memory.md) | CPU bursts | Queue mapping and outstanding writes |

## Starting external DMA on a hardware event

Use `g2_dma_arm_event()` on an exclusively owned E1 or E2 channel with a
continuous-transfer peripheral and a normal or external `ASIC_EVT_*` source.
Clear stale device events before arming and generate a new edge afterward.
The trigger registers are shared, so a second arm returns `EBUSY`. The driver
does not change the CPU interrupt masks. Keep ordinary AICA and BBA transfers
on their existing APIs.

Treat a waiting channel as active even when its start bit is clear.
Use a bounded wait and cancel on timeout. A hardware event can be absent
indefinitely, including on emulators without G2 trigger support.

## Cancellation on G2

Call `g2_dma_get_status()` to inspect the channel. A timeout from `g2_dma_wait()` ends the wait. The engine may still own the buffer. When abandoning the operation, check `g2_dma_cancel()`.

| Result | Required response |
| --- | --- |
| `0` | The active transfer was cancelled. Do not wait for a completion callback for that cancelled transfer. Resolve other consumers separately. |
| `-1` with `EBUSY` | Stop has not been acknowledged. Retain the destination, source, callback state and lease. Retry or wait for completion. |
| Other error | Check channel selection and current state. An operation may already have completed. Account for its normal callback. |

For [bridge staging](../../examples/dreamcast/cdrom/direct-gaps-stage), finish the G1 transfer before starting G2. The second transfer still needs the SRAM lease. Release the lease only after both engines have retired. Never treat an active network receive area as scratch storage.

## Detailed reference

- [G2 DMA state and ownership](#g2-dma-state-and-ownership)
- [GAPS bridge ownership](#gaps-bridge-ownership)

## G2 DMA state and ownership

KOS already provided four G2 DMA channels and width-specific PIO helpers. This
topic preserves the existing transfer entry point while making its validation,
cache behavior, channel state, and interaction with G2 PIO explicit.

### PIO critical sections

`g2_lock()` now records the suspend register for all four channels, suspends
each channel, and waits for the SH-4/G2 FIFO to drain. `g2_unlock()` restores
each exact value. A PIO access therefore cannot accidentally resume a transfer
which its owner had already suspended, and channel 3 is no longer omitted.
Nested locks compose: the inner lock restores the outer suspended state, and
the outer lock restores the original owner state.

Default Dreamcast startup halts before constructors or `main()` if mandatory
G2 DMA setup fails. Explicit peripheral initialization returns the failure
and releases its sound-memory gate. Use the
[G2 state example](../../examples/dreamcast/basic/dma/g2-state) for a normal
transfer/state check; it does not inject a failed boot.

### Submission contract

Main-RAM admission uses `HW_MEMSIZE`, independently of the retail/development
board type used to size PVR RAM. A 32 MiB retail RAM mod may submit canonical
upper-bank buffers without pretending it has development-board VRAM or sound
RAM. Cache aliases are still checked separately, and a transfer cannot cross
the detected RAM end. Host range/register tests cover this distinction; real
32 MiB DMA behavior remains a hardware-validation gate.

`g2_dma_transfer()` rejects zero-length, non-32-byte-multiple, oversized,
invalid-direction, and out-of-range transfers. It no longer rounds an invalid
length upward beyond the caller's buffer. A blocking transfer is rejected from
interrupt context.

The root-bus endpoint must cover contiguous system RAM or one PVR-RAM
aperture. With the MMU disabled, P0, P1, P2, and P3 aliases are accepted; with
the MMU enabled, only direct P1/P2 aliases are accepted. Translated P0/P3
mappings cannot be represented by one physical DMA span. Status snapshots
identify system RAM, the 64-bit PVR aperture, or the 32-bit PVR aperture.

The G2 endpoint follows different rules: it is a bus address, not a virtual
SH-4 mapping. Physical addresses such as the AICA RAM window, along with their
ordinary P1/P2/P3 aliases, normalize through the controller's 29-bit address
field even when the MMU is enabled.
The entire external span must stay within G2 Area 0 or Area 5; addresses into
other buses and spans crossing that boundary are rejected before programming.

### Cache and terminal state

Cacheable system-RAM sources are written back before a transfer to G2.
Cacheable system-RAM destinations are invalidated before a transfer from G2
and again only after the engine reaches a terminal state. P2 system RAM and
both PVR-RAM apertures bypass cache maintenance. The caller remains responsible
for excluding rendering, texture upload, or another DMA user of the same PVR
range.

The bridge SRAM window has an additional ownership rule. Every G2 transfer
whose external endpoint falls in that window must be fully contained in a live
SRAM lease. The transfer claims that lease until completion or cancellation.
A simultaneous G1 or G2 DMA anywhere in the bridge SRAM window therefore fails
with `EBUSY`, even on a different lease, instead of relying on undocumented DMA
ordering. Both NETWORK and STAGING owners may authorize either engine. The
claim does not fence autonomous NIC RX/TX; the network driver must coordinate
its own buffers. See [GAPS ownership](#gaps-bridge-ownership).

Every channel exposes a coherent status snapshot containing state, requested
and remaining bytes, sequence, completion/cancellation totals, result, and
callback-pending state. Completion publishes terminal state and wakes the
waiter before invoking the interrupt-context callback. A callback may submit a
new operation on the same channel without the old completion clearing the new
callback state.

Each reserved waiter has its own generation and result slot. Async callback
chains may run and finish before that waiter resumes without consuming its
notification or overwriting its result. A second blocking submission cannot
take the reserved slot (`EBUSY`). No semaphore token is generated when nobody
is waiting; late tokens are drained only when reserving a new wait slot.

`g2_dma_wait()` permits one explicit waiter on an active channel; a legacy
blocking submission already occupies that role. `g2_dma_suspend()`,
`g2_dma_resume()`, and `g2_dma_cancel()` operate on the same channel state.
Cancellation requests stop and reads back the engine busy bit. Only confirmed
idle permits cache invalidation, callback suppression, lease release and
publishing `ECANCELED`. A still-busy engine returns `EBUSY`, retaining all
ownership for retry or natural completion; the call does not spin. Successful
stop acknowledges the channel's pending completion source. Submission also
clears stale completion status and resets the prior suspend request. A delayed
IRQ cannot complete a new operation while its engine is still busy.

A timed wait abandons only the wait role, not DMA or buffer ownership. It uses
one deadline and checks its captured completion before reporting a wait error.

Shutdown fences completion IRQ delivery while active channels are disabled and
their callbacks detached, then releases the exclusive ASIC event claims and
destroys the existing per-channel semaphores. This prevents a completion from
racing shutdown and being published once as success and again as cancellation.
Shutdown refuses any unconsumed waiter (even one already signaled) or a failed
hardware stop, reporting `EBUSY` through the existing void API's errno. The
driver stays initialized for retry with its IRQ claims/semaphores intact;
channels already stopped in that attempt remain cancelled. Callers must stop
and join users before global hardware/ASIC teardown, which cannot safely
continue merely because the local shutdown call returned.
Initialization does not publish readiness until all four event claims and
semaphores exist. Initialization and shutdown must run in thread context, and
overlapping lifecycle changes fail rather than exposing a partially created or
partially destroyed channel set. Channel operations recheck readiness after
fencing IRQ delivery, closing admission races with shutdown.

### Resource cost

The implementation adds fixed bookkeeping for four hardware channels. It does
not allocate heap memory, create threads, reserve transfer buffers, or perform
periodic work. Callers continue to own every DMA buffer.

### Integrated consumers

The SPU request worker retains a request and its borrowed buffer when a stop
has not been acknowledged; it retries or observes natural completion. The
original cancellation/deadline result is preserved on late completion. The
synchronous Chunk GAPS reader drains active G2 DMA before returning its
destination buffer on a timeout. Thus these deadlines are not a guarantee of
immediate return from an unresponsive engine: memory safety requires quiescence.
Bridge/network staging ownership policy remains in the direct-access series.

`examples/dreamcast/sound/spu-lifetime` runs the real request workers against
a simulated G2 engine that refuses stop requests. Cancellation and deadline
cases verify that destruction and callback publication wait for completion.
`spu-transfer` separately exercises actual emulated DMA and PIO round trips.

## GAPS bridge ownership

### Ownership contract

The bridge has one 32 KiB SRAM window and one active software owner. Ownership
is not a hardware restriction on G1 addressability. Both STAGING and NETWORK
owners can authorize G1 disc DMA or G2 DMA through their SRAM leases.

Three lifetimes are distinct:

| Resource | Lifetime | Purpose |
| --- | --- | --- |
| Owner token | Driver acquisition through successful shutdown | Excludes another driver or independent staging user |
| SRAM lease | Allocation through explicit free | Assigns a buffer within the owner's window |
| DMA claim | Engine start through retirement | Serializes G1/G2 transfers across the entire window and prevents freeing the active lease |

A NETWORK owner must also coordinate the NIC's autonomous RX/TX accesses.
The DMA claim is not a NIC fence. The BBA driver reserves the 16 KiB RX ring
and 8 KiB wrap guard under one lease so a single aligned G2 copy can span the
end of the ring. A separate lease covers four 2 KiB TX buffers. Applications
must not borrow these addresses for independent staging. Allowing owner-authorized G1 does not add
a disc-to-network packet API or make concurrent buffer reuse safe.

### Lifecycle and migration

Replace `gaps_init()` with `gaps_acquire(role, &owner)` and `gaps_shutdown()`
with `gaps_release(owner)`. Pass that owner as the new first argument to
`gaps_sram_alloc()` and `gaps_sram_reserve()`. Rebuild callers: this changes the
fork's API/ABI. Repeated acquisition is rejected even for the same role; this
is not a reference count. Tokens are capabilities, not thread identifiers.

Acquisition clears SRAM. STAGING disables NIC interrupts, RX/TX and PCI bus
mastering. NETWORK is the deliberate KOS driver takeover path. Allocation,
free and ownership transitions require thread context. Stop admitting work,
drain workers/transfers and quiesce the NIC before freeing leases and releasing
ownership. Release refuses outstanding leases. A failed shutdown retains its
remaining leases/token; handle the error and retry after the cause is resolved.
Do not treat a failed shutdown as permission to initialize a different driver.

The BBA's restartable stop closes TX and RX admission, checks callers, DMA
sequences and callbacks, then joins its worker. It retains the NIC and leases.
Final shutdown also blocks new bridge transfers and allocations, masks NIC
interrupts, disables RX/TX and waits for the controller reset to clear. The
driver checks command and interrupt-mask readback before releasing its IRQ
claim and leases. GAPS verifies PCI bus mastering and the bridge gate are off
before clearing the owner. Serialize lifecycle calls and retry a failed
checked shutdown only after its cause has cleared.

### Resident dcload

An IP or unclassified resident dcload loader blocks STAGING before register
writes or SRAM clearing. A known serial loader does not. Detection is
conservative and does not prove that an IP loader is using this specific BBA
rather than a different network adapter.

KOS NETWORK acquisition remains allowed for the existing network takeover
workflow. While KOS owns the bridge or transitions it, native loader calls are
rejected with `EBUSY`, except the existing workspace/host-info setup calls.
Supported console/file services must use KOS's network transport. That socket
backend does not implement `DCLOAD_GDBPACKET`; do not infer full GDB support.

For a normal return to dcload-IP, rebuild the kernel and relink the program
with its startup object. KOS recognizes the dcload-IP 2.0.3 launch layout by
the loader entry, syscall vector, saved stack, return address and VBR. Finish
all console and file calls before final shutdown. A busy transport can refuse
shutdown. When the connected console socket still uses the active BBA, KOS
sends a best-effort `DC00` exit notice before stopping TX. UDP delivery is
unconfirmed, especially if the link or default interface changed.

After checked NIC and bridge retirement, the role stays `GAPS_ROLE_LOADER`.
Both staging and a second takeover remain blocked. KOS skips the native EXIT
syscall and returns to loader startup, which initializes the adapter afresh.
Native file, console and debugger calls cannot resume in the departing
program. After takeover, `arch_exec()` starts the replacement image with the
loader console disabled so it cannot use stale adapter state. Unknown loaders and mismatched return state still block final
release with `EBUSY`. Legacy exit can enter the diagnostic wait. Use disc or
known serial-loader boot for standalone staging.

### Validation boundaries

Host tests exercise owner/lease lifetimes, loader refusal before writes,
transition exclusion and global G1/G2 serialization, including G1 under
NETWORK ownership. Target builds check compilation/linkage. Neither proves
electrical bus behavior, NIC quiescence timing or concurrent network shutdown
on physical hardware. Those remain hardware-validation gates. Emulator success
alone must not be reported as physical G1-to-BBA DMA proof.

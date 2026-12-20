# Interrupts, timers and VBlank

[Manual](../README.md) · [Previous · Threads, fibers and services](execution.md) · [Next · Memory, caches and store queues](memory.md)

An interrupt handler runs in the interrupted program's context. Capture the smallest useful observation, signal a consumer and return. Leave allocation, file access and potentially blocking waits to a thread.

## Select the clock or event source

| Need | Interface | Example |
| --- | --- | --- |
| Elapsed time or deadlines | [Timer](../../include/kos/timer.h) and [timer events](../../include/kos/timer_event.h) | [Timer event](../../examples/dreamcast/basic/threading/timer-event) |
| Exclusive periodic hardware timer | [TMU](../../kernel/arch/dreamcast/include/arch/timer.h) | [TMU1](../../examples/dreamcast/basic/threading/tmu1-channel) |
| Ordered updates at vertical blank | [VBlank](../../kernel/arch/dreamcast/include/dc/vblank.h) | [Priority and removal](../../examples/dreamcast/basic/threading/vblank-priority) |
| Exclusive device interrupt | [ASIC](../../kernel/arch/dreamcast/include/dc/asic.h) | [Claim and release](../../examples/dreamcast/basic/asic-event-claim) |
| Frame work that can block | [Deferred VBlank adapter](execution.md#deferred-vblank-callbacks) | [Service delivery](../../examples/dreamcast/basic/threading/fiber-vblank-service) |

Install the consumer before enabling the producer. During teardown prevent further submissions, disarm the source and account for any callback already running or queued. Removing an interrupt handler cannot retract work it posted to a service. Keep callback data alive until that consumer has drained.

If a periodic update runs late, distinguish a missed hardware event from delayed processing. Record a sequence number at the interrupt and compare it with the sequence observed by the consumer. A render ticket has a separate [completion contract](video.md).

## Detailed reference

- [ASIC event ownership](#asic-event-ownership)
- [Exclusive TMU1 ownership](#exclusive-tmu1-ownership)
- [VBlank callback ordering and removal](#vblank-callback-ordering-and-removal)

## ASIC event ownership

KOS historically exposed ASIC event handler installation and interrupt-mask
changes as independent operations. That remains useful for simple, internal
users, but it cannot prevent two drivers from believing they own the same
event source. The driver provides an optional exclusive claim without changing the
legacy API.

### Claim lifecycle

`asic_evt_claim()` atomically verifies that an event has no handler and is not
enabled at any ASIC interrupt level, installs the handler, records its chosen
level, enables the source, and returns an opaque generation token. It allocates
no memory and creates no thread. The handler remains an ordinary
interrupt-context callback.

The token is required for `asic_evt_claim_mask()`,
`asic_evt_claim_unmask()`, and `asic_evt_release()`. Releasing a claim disables
the event at every level before removing its handler. Reclaiming the same event
produces a new generation, rejecting tokens from previous generations. The
generation field is 16 bits and wraps after 65,535 claims of the same event;
callers must discard tokens after release, not retain them indefinitely.

Claims fail with `EBUSY` instead of taking over an existing handler or enabled
mask. This preserves hardware state established by a driver which has not yet
adopted claims.

### Interaction with existing APIs

Legacy handler installation, removal, enable, and disable calls refuse to
change an exclusively claimed event and set `errno` to `EBUSY`. Existing
unclaimed users retain their previous behavior.

Threaded handlers are also tracked explicitly. They cannot replace claims, and
claims cannot replace them. Removing a threaded handler joins and destroys its
worker. Removal from that same worker is rejected with `EDEADLK`, avoiding a
self-join. ASIC shutdown drains any threaded handlers still registered.

Installing a threaded handler or removing an existing threaded handler from
interrupt context is rejected with `EPERM`, before allocating a worker or
detaching/freeing its data. Worker destruction may join; it is not an IRQ-safe
operation. Removal of ordinary non-threaded handlers retains its IRQ-safe path.

`asic_evt_disable_all()` is intentionally lifecycle-global: ASIC startup and
shutdown may disable every mask regardless of individual ownership. Drivers
must not treat a claim as surviving ASIC shutdown.

### Inspection and cost

`asic_evt_get_status()` returns a coherent snapshot containing enabled levels,
handler and claim presence, and a 64-bit dispatch count. Snapshot collection
briefly disables interrupts so a 32-bit SH-4 never observes a torn count.

The ownership tables are fixed kernel metadata. A claim has no heap, stack, or
periodic-work cost; threaded handlers retain their existing per-handler worker
cost only when explicitly requested.

## Exclusive TMU1 ownership

This opt-in mechanism reserves TMU1 for one caller, configures a periodic
down-counter, and restores the previous stopped channel configuration on
release. TMU0 remains the scheduler timer and TMU2 remains the uptime timer.
It adds no thread, fiber, shared workqueue, graphics or SH4ZAM dependency.

### Admission and lifecycle

The driver keeps one owner pointer. Claim allocates one small control structure.
Reserved TMU0/TMU2, an existing
TMU1 claim, a running TMU1, or a pending TMU1 underflow reject admission. Claim
and release are thread-context operations. Configure/start/stop/snapshot use
short interrupt-masked critical sections; callbacks execute in IRQ context.
The callback may stop its own timer, but cannot block, allocate or release it.

The pending-underflow check is deliberate: UNF is set by hardware. Software
can clear it but cannot recreate a cleared event by writing its saved bit back.
The prior owner must handle or explicitly clear it before handing TMU1 off.
An admitted claim preserves TCOR, TCNT, TCR configuration, IRQ handler/data and
priority. Release stops owned activity, restores the saved state and frees the
control structure. It does not resume a legacy timer: admission requires it
to have been stopped.

Legacy timer mutators refuse TMU1 with EBUSY while claimed, including the void
priority-control wrappers (which set errno). Read-only legacy observations
remain available. Direct register writes and generic IRQ handler/priority
changes bypass this API; callers must coordinate them. Release requires the
owner to prevent new calls and finish other thread-context users. Released
handles must never be reused; pointer identity is not a generation token.

### Counts and timing

The new API programs a logical N-tick period as TCOR/TCNT = N - 1. Supported
divisors are 4, 16, 64, 256 and 1024. A null callback leaves interrupts masked;
expirations counts handled IRQs, not all physical wraps in polling mode.
Long masking may coalesce multiple wraps into one pending flag.

Starting an already-running channel is a no-op, preserving pending state.
Starting a stopped configured channel resumes its count and discards its old
pending flag. Reconfigure first to restart with a full period. Snapshot count
and running state are coherent against software mutation, but the hardware
counter itself continues to advance.

Conversions use the existing KOS peripheral-clock constant, round tick-to-ns
down and ns-to-tick up, and reject results exceeding UINT32_MAX ticks.
Zero duration converts to zero ticks, but a zero configured period is invalid.
Elapsed snapshots report only modulo-one-period elapsed ticks.

The existing TMU0/TMU2 reload conventions and uptime sampling algorithm are
unchanged. Legacy timer_prime now rejects speed zero and uses a wide divisor
to prevent multiplication overflow. TMU1 does not promise exact wall
clock calibration, change CLOCK_MONOTONIC/RTC behavior, or alter timer events.

The [Renesas SH7750 family hardware manual, section 12.2.5](https://www.renesas.com/en/document/mah/sh7750-sh7750s-sh7750r-group-users-manual-hardware)
documents TCR/UNF and counter behavior. No proprietary SDK material is included.

## VBlank callback ordering and removal

KOS multiplexes the beginning-of-VBlank interrupt across registered handlers.
The driver provides deterministic priority ordering and makes callback removal safe
while the list is being dispatched. It creates no thread, periodic activity, or
permanent buffer beyond the existing VBlank interrupt.

### Ordering

`vblank_handler_add_prio()` accepts priorities from 0 through 255. Lower values
run first. Explicit registrations at the same priority run newest first.
The legacy `vblank_handler_add()` uses priority 128 and preserves registration
order among legacy handlers. Explicit registrations at 128 run ahead of legacy
handlers, even when registration of the two APIs is interleaved. Existing code
using only the legacy API therefore keeps its previous ordering.

Registration allocates one small handler record and therefore remains a
thread-context operation. A null callback fails with `EINVAL`; interrupt-context
registration fails with `EPERM`.

### Mutation during dispatch

A callback may remove itself or another handler. Removal marks the target
inactive while interrupts are disabled, so a later callback removed during the
same dispatch is skipped. The list node remains valid until traversal has
finished, preventing use-after-free of either the current node or its successor.

Heap reclamation never occurs in the VBlank interrupt. Removed records are
detached and freed by the next thread-context add/remove operation, or by
VBlank shutdown. If no later thread-context operation occurs, the bounded
records remain inactive until shutdown.

Removal is also safe from another interrupt context because it only marks the
record; reclamation follows the same thread-context rule. Callbacks themselves
remain ordinary interrupt handlers and must not block, allocate, or perform
unbounded work.

# Threads, fibers and services

[Manual](../README.md) · [Previous · Startup, tools and diagnostics](system.md) · [Next · Interrupts, timers and VBlank](events.md)

Choose the unit of execution by asking what must keep running when an operation blocks.

| Requirement | Interface | Scheduling cost |
| --- | --- | --- |
| Independent blocking I/O | [Threads](../../include/kos/thread.h) | A schedulable thread and stack |
| Cooperative switch inside one thread | [Fibers](../../include/kos/fiber.h) | Per-fiber context and stack, shared carrier thread |
| Several cooperating services with mailboxes | [Service Executor](../../include/kos/fiber_service.h) | One executor thread and the configured service stacks and queues |
| Finite job or deadline | [Workqueue](../../include/kos/workqueue.h) | A worker thread per queue |
| Persistent worker with its own routine | [Worker thread](../../include/kos/worker_thread.h) | Dedicated thread |

## A carrier that must stay responsive

Attach the thread with `fiber_attach()`. Create fibers with `fiber_create()`, retain their stacks, then use `fiber_switch()` to transfer control. A blocking thread wait stalls every fiber on that carrier. Use [fiber synchronization](../../include/kos/fiber_sync.h) for cooperative waits or the [disc adapter](disc.md#fiber-integration) for an application-owned fiber. Do not destroy a running fiber or release a suspended stack that can still resume.

A game may run one Service Executor. Create it, add every service, configure their mailboxes and then start it. Another executor can be prepared ahead of time. Starting it returns `EBUSY` until the first carrier has been joined. If destruction fails, retain the executor and its stacks for retry.

The [KUI inspector](../../addons/libKUI/README.md) uses `fiber_snapshot()` for ordinary threads and `fiber_service_snapshot()` for the executor. The kernel marks the carrier with `THD_SERVICE_EXECUTOR`. Thread names do not determine the role. Each call copies one page. Entries can change between calls.

The mailbox copies a message. A pointer inside that message still points to the producer's storage. Arrange an acknowledgement before recycling that storage.

| `fiber_service_post()` outcome | Action |
| --- | --- |
| Accepted | Let the service consume the message. A separate mutex or event wait still needs its own wakeup. |
| `EAGAIN` | Apply a bounded retry or drop policy. Never spin in an interrupt while the consumer needs the CPU. |
| `ECANCELED` | Stop posting to that service. Reclaim work that was never accepted. |

Stop all producers, request service shutdown and join through `fiber_service_executor_destroy()` from outside the executor. Release shared state after successful destruction. Compare the [queue](../../examples/dreamcast/basic/threading/fiber-service-queue), [lifecycle](../../examples/dreamcast/basic/threading/fiber-service-lifecycle) and [plain fiber](../../examples/dreamcast/basic/threading/fiber) examples. The core and service-enabled fiber providers are mutually exclusive at link time.

## Detailed reference

- [Workqueue jobs and cancellation](#workqueue-jobs-and-cancellation)
- [Deferred VBlank callbacks](#deferred-vblank-callbacks)

## Workqueue jobs and cancellation

KOS workqueues provide one-shot or deadline-scheduled callbacks on a dedicated
thread. They are intended for finite thread-context work and do not replace
ordinary KOS threads whose persistent state or blocking behavior is part of
their contract.

### Checked job operations

`workqueue_enqueue_ex()` rejects malformed jobs, a duplicate pending instance,
a stopped queue, and requeue suppressed by an active cancellation. A callback
may still enqueue its own job once to implement periodic work. Jobs remain
caller-owned and must stay alive while queued, running, or cancelling.
One job may belong to only one queue at a time. Do not mutate pending job fields.
After requeueing itself, a callback must not change those fields again until its
next invocation. Independent producers must be quiesced before a caller relies
on cancellation to release storage; cancellation cannot prohibit future calls.

`workqueue_cancel_ex()` first removes a pending instance. If the callback is
already running, cancellation establishes a barrier, waits for the callback to
return, and removes any requeue that raced establishment of the barrier. An
attempt by the running callback to requeue after the barrier returns
`ECANCELED`. Self-cancellation reports `EDEADLK` instead of blocking the worker
on itself. Barriers are tracked per job, so that callback may still cancel a
different pending job while its own external cancellation is draining.

`workqueue_job_get_info()` copies queued, running, and cancelling state while
holding the queue lock. A periodic callback which has already requeued itself
can be both running and queued; these states describe distinct instances of the
same caller-owned job record.

The original void enqueue and cancel functions remain as source-compatible
wrappers around the checked operations. They deliberately discard the result.
New code should use the checked forms when rejection changes program behavior.

### Deadlines and shutdown

The worker keeps the pending list in absolute millisecond order. Deadlines
farther away than the signed condition-variable timeout range are waited in
bounded slices and re-evaluated, avoiding integer truncation or premature
execution.

Queue shutdown rejects new work, wakes the worker, joins it, and is serialized
when multiple threads request shutdown concurrently. A callback may request
that its queue stop, but cannot join or destroy its own worker thread.
Pending jobs are discarded without running; the active callback must return
before an external kill completes. Failed joins leave the stopped queue alive
for a retry, and successful joins clear the borrowed thread handle. Never join,
detach, or destroy that worker independently. Queue destruction must be serialized
against all other users, including concurrent kill/cancel calls. No forcibly
terminated callback or general stop-all-workers guarantee is introduced.

### Interrupt ingress

Workqueue enqueue, cancel, and state-query operations take a KOS mutex and are
not interrupt-safe. Interrupt handlers should acknowledge hardware, copy a
small bounded event into an IRQ-safe subsystem queue when one exists, and wake
thread-context processing. That ingress queue must provide explicit
backpressure when it is full.

## Deferred VBlank callbacks

The native VBlank API remains an IRQ dispatcher. The kernel adapter in
[`<kos/fiber_vblank.h>`](../../include/kos/fiber_vblank.h) needs no extra link flag.
It runs ordered callbacks on one caller-scheduled
child fiber, using either the core fiber runtime or the mutually exclusive
SH4ZAM runtime. No math wrappers or extra FPU saves are added by the adapter.
Choose `KFIBER_ATTACH_MATH_CONTEXT` on the runtime/executor if callbacks retain
XMTRX across yields; the selected provider implements that preservation.

### Ordering and overload

Allocate a fixed registration capacity, add callbacks, then start. Lower numeric
priorities run first; ties run newest first. The list is immutable after start.
Stop and replace the dispatcher to reconfigure it. There is deliberately no
allocation, list mutation, or general callback execution in the IRQ path.

Only a pending frame counter is retained, saturated at `UINT32_MAX`. The IRQ
signals on its zero-to-nonzero transition. Dispatch atomically takes that count
and runs one ordered batch. All callbacks see the same count. Frames arriving
while callbacks run become one subsequent batch, not an unbounded work queue.
Callback order survives cooperative yields; a stalled earlier callback delays
all later callbacks. Priority is batch order, not preemption or a deadline.

Callbacks run after the interrupt when their owner schedules them. Display
register changes that must occur during blanking still belong in bounded IRQ
callbacks. Blocking a KOS thread from a fiber blocks all siblings, so use
cooperative waits and short work units. Do not yield with hardware ownership,
ordinary KOS mutexes, or temporary incompatible FPU modes held.

### Core fiber use

See `examples/dreamcast/basic/threading/fiber-vblank`. Attach the application
thread and create a child dispatcher plus a manual-reset fiber event. The IRQ
wake callback only sets that event. The child waits, clears the event **before**
dispatching, then dispatches one batch. The application's main fiber schedules
ready children. There is no hidden thread and no Service Executor dependency.

### Service Executor use

See the [VBlank service example](../../examples/dreamcast/basic/threading/fiber-vblank-service). Register one persistent service. The IRQ calls
`fiber_service_wake()`. The service dispatches pending batches and yields between
them, waiting only after dispatch reports no pending work. Recheck the batch
counter after yielding: the executor may consume wake hints while an earlier
callback is still suspended. This is why blindly waiting after each batch could
strand pending work. Separate service fibers do not provide callback ordering.


### Shutdown

Stop the adapter before destroying an event, service, executor or VBlank itself.
Stop unregisters the IRQ and discards pending work, but does not wake a parked
consumer or join it. An already-selected callback can finish; callbacks not yet
selected are skipped. Wake and finish the application child, or destroy/join
the executor, then destroy the adapter. Destruction fails with `EBUSY` while
started or inside dispatch, including while a callback is suspended. Never
forcibly destroy such a fiber: its dispatch cannot unwind. The caller serializes
lifecycle operations and prevents future calls through destroyed pointers.
